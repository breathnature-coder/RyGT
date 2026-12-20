// SPDX-License-Identifier: GPL-2.0-or-later
// DIAG-GT7-933: bounded sampling, separate from the production Release.
#pragma once
#include <cstdint>
#include <cstddef>
namespace Vulkan::Gt7PassProfile {
inline constexpr std::uint32_t Interval = 59;
inline constexpr std::uint32_t Queries = 128;
inline constexpr std::uint32_t Pools = 16;
inline constexpr std::uint32_t ListsPerFrame = 4;
inline constexpr bool Sample(std::uint64_t frame, bool enabled, bool in_race,
                             bool serial, bool supported, std::size_t pending,
                             std::uint32_t sampled_lists) noexcept {
    return enabled && in_race && serial && supported && frame != 0 &&
           frame % Interval == 0 && pending < Pools && sampled_lists < ListsPerFrame;
}
// Vulkan valid bits may be below 64. Wrap subtraction within the queue's counter width.
inline constexpr std::uint64_t TimestampMask(unsigned valid_bits) noexcept {
    return valid_bits == 0 || valid_bits > 64 ? 0 :
           valid_bits == 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << valid_bits) - 1;
}
inline constexpr std::uint64_t Elapsed(std::uint64_t begin, std::uint64_t end,
                                       std::uint64_t mask) noexcept {
    return (end - begin) & mask;
}
// Reserve the final query for the end of the list even when intermediate markers fill it.
inline constexpr bool Mark(std::uint32_t used, std::uint32_t capacity) noexcept {
    return used < capacity && capacity - used > 1;
}
} // namespace Vulkan::Gt7PassProfile
