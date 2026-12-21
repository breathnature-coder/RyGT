// SPDX-License-Identifier: GPL-2.0-or-later
// PERF-GT7-935: target only the measured high-cost ordinary colour pipeline pairs.
#pragma once
#include <array>
#include <cstdint>

namespace Vulkan {
struct Gt7HotColourPair {
    std::uint64_t vertex, fragment;
};
inline constexpr std::array<Gt7HotColourPair, 7> Gt7HotColourPairs{{
    {0xbfa922ca, 0x0b1b18e3}, // most costly measured instanced/indirect colour intervals
    {0x336b946e, 0x31f6e05d}, // instanced direct
    {0x53124176, 0x4ac3a84b},
    {0xaa11f7b2, 0x0989107a},
    {0xe2352221, 0x7df429fc},
    {0x9a3b971c, 0xbd05ef1d},
    {0xc6113ba0, 0x218c185a}, // ordinary direct draws
}};
constexpr bool Gt7HotColourPairMatches(std::uint64_t vs, std::uint64_t ps) noexcept {
    for (const auto& pair : Gt7HotColourPairs)
        if (pair.vertex == vs && pair.fragment == ps) return true;
    return false;
}

// No shader rewrites or render-state changes. Only replace a fast linked ordinary
// pipeline by a whole optimized driver build. Leave every protected path alone.
struct Gt7HotColourAdmission {
    bool requested, nvidia, libraries, vertex, fragment, colour;
    bool tessellation, geometry, emulated, shader_objects, libraries_only;
    bool lto, auxiliary, lds;
    std::uint64_t vs, ps;
    constexpr bool Whole() const noexcept {
        return requested && nvidia && libraries && vertex && fragment && colour &&
               !tessellation && !geometry && !emulated && !shader_objects && !libraries_only &&
               !lto && !auxiliary && !lds && Gt7HotColourPairMatches(vs, ps);
    }
};
} // namespace Vulkan
