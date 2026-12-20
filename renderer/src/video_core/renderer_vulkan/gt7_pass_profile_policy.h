// SPDX-License-Identifier: GPL-2.0-or-later
// DIAG-GT7-934: sample entire serial frames, not just their first four lists.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstddef>
namespace Vulkan::Gt7PassProfile {
inline constexpr std::uint32_t Interval = 89;
inline constexpr std::uint32_t Queries = 16384;
inline constexpr std::uint32_t DetailedQueries = 32;
inline constexpr std::uint32_t Pools = 4;
inline constexpr std::uint32_t ListsPerFrame = 2048;
inline constexpr bool Sample(std::uint64_t frame, bool enabled, bool in_race,
                             bool serial, bool supported) noexcept {
    return enabled && in_race && serial && supported && frame != 0 && frame % Interval == 0;
}
// Adjacent coarse and detailed samples each see both checkerboard frame parities.
inline constexpr bool Detailed(std::uint64_t frame) noexcept {
    return (frame / Interval) % 4 < 2;
}
inline constexpr std::uint32_t Capacity(std::uint32_t used, std::uint32_t lists,
                                         bool detailed) noexcept {
    if (lists >= ListsPerFrame || used > Queries - 2) return 0;
    return std::min(Queries - used, detailed ? DetailedQueries : 2u);
}
inline constexpr std::uint64_t TimestampMask(unsigned valid_bits) noexcept {
    return valid_bits == 0 || valid_bits > 64 ? 0 :
           valid_bits == 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << valid_bits) - 1;
}
inline constexpr std::uint64_t Elapsed(std::uint64_t begin, std::uint64_t end,
                                       std::uint64_t mask) noexcept {
    return (end - begin) & mask;
}
// Reserve the final query for the end of each list even when intermediate markers fill it.
inline constexpr bool Mark(std::uint32_t used, std::uint32_t capacity) noexcept {
    return used < capacity && capacity - used > 1;
}
} // namespace Vulkan::Gt7PassProfile
