// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace Native {
// PERF-SGT-919: take a bounded row snapshot while the caller holds the same
// mutex used by SubVersion. Zero is a real "never drawn" version; only missing
// entries use the whole-image version. No version is inferred from neighbours.
inline void ReadSubresourceVersionRun(std::span<const std::uint64_t> versions,
                                      std::uint64_t whole, std::uint32_t layers,
                                      std::uint32_t mip, std::uint32_t first,
                                      std::span<std::uint64_t> out) {
    for (std::size_t i = 0; i < out.size(); ++i) {
        const auto layer = first + static_cast<std::uint32_t>(i);
        const auto at = std::uint64_t(mip) * layers + layer;
        out[i] = layer < layers && at < versions.size() ? versions[static_cast<std::size_t>(at)]
                                                       : whole;
    }
}

// The normal per-layer tracker supports up to 16 mips and 64 layers. Keep
// insertion order in the existing vector, only accelerate key -> index.
// For unusual packed keys use the caller's original linear search.
class SubresourcePickIndex {
public:
    static constexpr std::size_t Missing = std::numeric_limits<std::size_t>::max();
    static bool Supports(std::uint32_t key) noexcept {
        return (key >> 16) < 16 && (key & 0xffffu) < 64;
    }
    std::size_t Find(std::uint32_t key) const noexcept {
        if (!Supports(key)) return Missing;
        const auto slot = Slot(key);
        return present[slot] ? indices[slot] : Missing;
    }
    void Remember(std::uint32_t key, std::size_t index) noexcept {
        if (!Supports(key)) return;
        const auto slot = Slot(key);
        indices[slot] = index;
        present[slot] = true;
    }

private:
    static std::size_t Slot(std::uint32_t key) noexcept {
        return (key >> 16) * 64 + (key & 0xffffu);
    }
    // Only the presence bitmap is initialized. An unused index is never read.
    std::bitset<16 * 64> present{};
    std::array<std::size_t, 16 * 64> indices;
};
} // namespace Native
