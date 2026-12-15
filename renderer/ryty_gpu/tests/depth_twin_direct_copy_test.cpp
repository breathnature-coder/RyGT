// SPDX-License-Identifier: GPL-2.0-or-later
#include "ryty_gpu/native/depth_twin_direct_copy.h"

#include <array>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <random>
#include <vector>

using namespace Native;
// Exercise the production format policy independently of a Vulkan driver.
enum class Format { eD16Unorm, eD32Sfloat, eR16Unorm, eR32Sfloat, eR32Uint,
                    eD24UnormS8Uint, eD16UnormS8Uint, eR16Sfloat, eR16Uint,
                    eR8G8Unorm, eR8G8B8A8Unorm, eUndefined };
using Image = DepthTwinImage<Format>;
constexpr DepthTwinExtent shadow{5120, 5120, 1, 1};
constexpr Image depth{Format::eD16Unorm, shadow, 1, 1, true, true, false, true, true};
constexpr Image color{Format::eR16Unorm, shadow, 1, 1, true, false, false, true, true};
static_assert(CanDirectDepthTwinCopy(true, true, true, depth, color, shadow, 16));
static_assert(CanDirectDepthTwinCopy(true, true, true, color, depth, shadow, 16));
static_assert(DepthTwinPayloadBytes(shadow, 2) == 50ull * 1024 * 1024);

int main() {
    // Feature, command switch, allocation identity, guest and actual shape,
    // sample count, aspects and usage are independently required.
    for (unsigned code = 0; code < 4096; ++code) {
        auto src = color, dst = depth;
        auto guest = shadow;
        const bool enabled = !(code & 1), feature = !(code & 2), distinct = !(code & 4);
        if (code & 8) src.two_dimensional = false;
        if (code & 16) dst.depth = 2;
        if (code & 32) src.samples = 2;
        if (code & 64) dst.stencil_aspect = true;
        if (code & 128) dst.depth_aspect = false;
        if (code & 256) src.transfer_src = false;
        if (code & 512) dst.transfer_dst = false;
        if (code & 1024) src.extent.layers = 2;
        if (code & 2048) guest.mips = 2;
        assert(CanDirectDepthTwinCopy(enabled, feature, distinct, src, dst, guest, 16) ==
               (code == 0));
    }
    // Both directions, format promotions, packed/multi-component color formats,
    // unsupported formats and wrong guest bit depths must never take the fast path.
    constexpr std::array formats{Format::eD16Unorm, Format::eD32Sfloat, Format::eR16Unorm,
        Format::eR32Sfloat, Format::eR32Uint, Format::eD24UnormS8Uint, Format::eD16UnormS8Uint,
        Format::eR16Sfloat, Format::eR16Uint, Format::eR8G8Unorm, Format::eR8G8B8A8Unorm,
        Format::eUndefined};
    unsigned format_cases = 0;
    for (auto d : formats) for (auto c : formats) for (unsigned bits : {0u, 16u, 24u, 32u}) {
        auto src = depth, dst = color;
        src.format = d; dst.format = c;
        const bool expected = (d == Format::eD16Unorm && c == Format::eR16Unorm && bits == 16) ||
          (d == Format::eD32Sfloat && (c == Format::eR32Sfloat || c == Format::eR32Uint) && bits == 32);
        assert(CanDirectDepthTwinCopy(true, true, true, src, dst, shadow, bits) == expected);
        assert(CanDirectDepthTwinCopy(true, true, true, dst, src, shadow, bits) == expected);
        format_cases += 2;
    }

    // Invalid/sanitized geometry must remain on the compatibility path.
    for (const auto e : {DepthTwinExtent{0, 5120, 1, 1}, DepthTwinExtent{5120, 0, 1, 1},
                         DepthTwinExtent{5120, 5120, 0, 1}, DepthTwinExtent{5120, 5120, 1, 0},
                         DepthTwinExtent{2, 2, 3, 1}, DepthTwinExtent{5120, 5120, 33, 1}}) {
        auto src = depth, dst = color;
        src.extent = dst.extent = e;
        assert(!CanDirectDepthTwinCopy(true, true, true, src, dst, e, 16));
    }

    // The production region walker covers every mip and layer exactly once.
    // Independently model old staged round-trips (with aligned offsets) and
    // direct per-subresource copies of random 16- and 32-bit payloads.
    std::mt19937 rng{917};
    for (unsigned test = 0; test < 2048; ++test) {
        const std::uint32_t w = 1 + rng() % 37, h = 1 + rng() % 31;
        const std::uint32_t mips = 1 + rng() % std::bit_width(std::max(w, h));
        const std::uint32_t layers = 1 + rng() % 6;
        const std::uint32_t texel = test % 2 ? 2 : 4;
        const DepthTwinExtent extent{w, h, mips, layers};
        std::vector<std::vector<std::uint8_t>> src(mips), direct(mips), staged(mips);
        std::uint64_t payload = 0;
        for (unsigned m = 0; m < mips; ++m) {
            const auto count = std::max(w >> m, 1u) * std::max(h >> m, 1u) * layers * texel;
            src[m].resize(count);
            for (auto& b : src[m]) b = static_cast<std::uint8_t>(rng());
            payload += count;
        }
        std::vector<std::uint8_t> scratch;
        unsigned visited = 0;
        ForEachDepthTwinMip(extent, [&](unsigned mip, unsigned width, unsigned height, unsigned count) {
            assert(mip == visited++ && width == std::max(w >> mip, 1u) &&
                   height == std::max(h >> mip, 1u) && count == layers);
            assert(src[mip].size() == width * height * count * texel);
            direct[mip] = src[mip];
            const auto at = DepthTwinStagedOffset(scratch.size());
            assert((at & 3) == 0 && at >= scratch.size() && at - scratch.size() <= 3);
            scratch.resize(at);
            scratch.insert(scratch.end(), src[mip].begin(), src[mip].end());
            staged[mip].assign(scratch.begin() + at, scratch.end());
        });
        assert(visited == mips && direct == staged && direct == src);
        assert(DepthTwinPayloadBytes(extent, texel) == payload);
    }
    std::cout << "depth twin direct copy: 4096 gate cases, " << format_cases
              << " format cases, 2048 mip/layer payload cases passed\n"
              << "5120x5120 D16: one 50 MiB intermediate payload avoided per eligible copy\n";
}
