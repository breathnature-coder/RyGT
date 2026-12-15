// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Native {

// PERF-SGT-916: Vulkan consumes dynamic offsets in set/binding/array order.
// Append only actual binds, with their already ordered per-set offsets. Gaps
// (including memo hits) must split runs; flush explicitly before a push.
// The input offset spans must remain alive until Flush, and Emit consumes or
// copies both spans synchronously (the command stream makes its own copy).
template<class Set, std::size_t MaxSets, std::size_t MaxOffsets = 128>
class DescriptorBindRun {
    static_assert(MaxSets > 0);
public:
    DescriptorBindRun() = default;
    DescriptorBindRun(const DescriptorBindRun&) = delete;
    DescriptorBindRun& operator=(const DescriptorBindRun&) = delete;

    template<class Emit>
    void Append(std::uint32_t index, Set set, std::span<const std::uint32_t> next,
                Emit&& emit) {
        // Borrow a lone dynamic span, even if it is over the merge capacity.
        // Split only when concatenation would require too much scratch.
        const bool overflow = !offsets.empty() && !next.empty() &&
            (offsets.size() > MaxOffsets || next.size() > MaxOffsets - offsets.size());
        if (count && (index != first + count || count == MaxSets || overflow)) {
            Flush(emit);
        }
        if (!count) first = index;
        sets[count++] = set;
        if (next.empty()) return;
        if (offsets.empty()) {
            offsets = next; // single-set and static+dynamic runs don't copy offsets
            return;
        }
        const auto previous = offsets.size();
        if (offsets.data() != scratch.data()) {
            std::copy(offsets.begin(), offsets.end(), scratch.begin());
        }
        std::copy(next.begin(), next.end(), scratch.begin() + previous);
        offsets = {scratch.data(), previous + next.size()};
    }

    template<class Emit>
    void Flush(Emit&& emit) {
        if (!count) return;
        emit(first, std::span<const Set>{sets.data(), count}, offsets);
        count = 0;
        offsets = {};
    }

private:
    std::array<Set, MaxSets> sets;
    std::array<std::uint32_t, MaxOffsets> scratch;
    std::uint32_t first = 0;
    std::size_t count = 0;
    std::span<const std::uint32_t> offsets;
};

} // namespace Native
