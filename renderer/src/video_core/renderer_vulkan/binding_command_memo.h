// SPDX-FileCopyrightText: Copyright 2026 RyGT Project
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>
#include <vector>

namespace Vulkan {

// Will Scarlett OPT-014 / PERF-GT7-006: a command list need not reissue
// identical bindings. Values are copied; no per-draw payload pointer survives.
// The caller invalidates after external command recording or list rotation.
template <class Layout, class Set, class Push, std::size_t Sets>
class BindingCommandMemo {
    static_assert(std::is_trivially_copyable_v<Push>);
public:
    void Invalidate() noexcept {
        layout_known = push_known = false;
        set_known.fill(false);
        pushed_known.fill(false);
    }
    void Prepare(Layout current, std::uint32_t point, std::uint64_t generation,
                 std::uint64_t commands = 0) noexcept {
        if (!layout_known || current != layout || point != bind_point || generation != epoch ||
            commands != command_epoch) {
            Invalidate();
            layout = current;
            bind_point = point;
            epoch = generation;
            command_epoch = commands;
            layout_known = true;
        }
    }
    bool SamePush(const Push& value) const noexcept {
        return push_known && std::memcmp(&push, &value, sizeof(Push)) == 0;
    }
    void NotePush(const Push& value) noexcept {
        std::memcpy(&push, &value, sizeof(Push));
        push_known = true;
    }
    bool SameSet(std::size_t index, Set value) const noexcept {
        return index < Sets && set_known[index] && dynamic_counts[index] == 0 &&
               sets[index] == value;
    }
    void NoteSet(std::size_t index, Set value) noexcept {
        if (index >= Sets) return;
        sets[index] = value;
        dynamic_counts[index] = 0;
        set_known[index] = true;
        pushed_known[index] = false;
    }
    // PERF-SGT-904: a dynamic binding is reusable only with the exact same
    // set and ALL offsets, in order, in the current prepared command state.
    // Keep a fixed-size copy; large arrays conservatively bind each time.
    static constexpr std::size_t MaxMemoizedDynamicOffsets = 32;
    bool SameDynamicSet(std::size_t index, Set value,
                        std::span<const std::uint32_t> offsets) const noexcept {
        return index < Sets && !offsets.empty() &&
               offsets.size() <= MaxMemoizedDynamicOffsets && set_known[index] &&
               sets[index] == value && dynamic_counts[index] == offsets.size() &&
               std::equal(offsets.begin(), offsets.end(), dynamic_values[index].begin());
    }
    void NoteDynamicSet(std::size_t index, Set value,
                        std::span<const std::uint32_t> offsets) noexcept {
        if (index >= Sets) return;
        if (offsets.empty() || offsets.size() > MaxMemoizedDynamicOffsets) {
            ForgetSet(index);
            return;
        }
        sets[index] = value;
        std::copy(offsets.begin(), offsets.end(), dynamic_values[index].begin());
        dynamic_counts[index] = static_cast<std::uint8_t>(offsets.size());
        set_known[index] = true;
        pushed_known[index] = false;
    }
    bool SamePushed(std::size_t index, std::span<const std::uint64_t> words) const noexcept {
        return index < Sets && pushed_known[index] && pushed[index].size() == words.size() &&
               std::equal(words.begin(), words.end(), pushed[index].begin());
    }
    void NotePushed(std::size_t index, std::span<const std::uint64_t> words) {
        if (index >= Sets) return;
        pushed[index].assign(words.begin(), words.end());
        pushed_known[index] = true;
        set_known[index] = false;
    }
    void ForgetSet(std::size_t index) noexcept {
        if (index < Sets) set_known[index] = pushed_known[index] = false;
    }
private:
    Layout layout{};
    std::uint32_t bind_point{};
    std::uint64_t epoch{};
    std::uint64_t command_epoch{};
    bool layout_known{}, push_known{};
    Push push{};
    std::array<Set, Sets> sets{};
    std::array<std::uint8_t, Sets> dynamic_counts{};
    std::array<std::array<std::uint32_t, MaxMemoizedDynamicOffsets>, Sets> dynamic_values{};
    std::array<bool, Sets> set_known{}, pushed_known{};
    std::array<std::vector<std::uint64_t>, Sets> pushed;
};
} // namespace Vulkan
