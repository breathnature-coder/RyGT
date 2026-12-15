// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <bit>
#include <cstdint>

namespace Native {

// PERF-SGT-917: use the actual created image format, not the guest format;
// the driver may have promoted an unsupported depth or color format.
struct DepthTwinExtent {
    std::uint32_t width{}, height{}, mips{}, layers{};
    constexpr bool operator==(const DepthTwinExtent&) const = default;
};

template<class Format>
struct DepthTwinImage {
    Format format{};
    DepthTwinExtent extent{};
    std::uint32_t depth{}, samples{};
    bool two_dimensional{}, depth_aspect{}, stencil_aspect{}, transfer_src{}, transfer_dst{};
};

template<class Format>
constexpr std::uint32_t DepthTwinBits(Format format, bool depth) {
    // A conservative subset of the Maintenance8 compatibility table matching
    // the native depth-twin formats already recognized by LiverpoolToVK.
    if (depth) {
        if (format == Format::eD16Unorm) return 16;
        if (format == Format::eD32Sfloat) return 32;
    } else {
        if (format == Format::eR16Unorm) return 16;
        if (format == Format::eR32Sfloat || format == Format::eR32Uint) return 32;
    }
    return 0;
}

template<class Format>
constexpr bool CanDirectDepthTwinCopy(bool enabled, bool maintenance8, bool distinct,
                                      const DepthTwinImage<Format>& src,
                                      const DepthTwinImage<Format>& dst,
                                      DepthTwinExtent guest, std::uint32_t guest_bits) {
    if (!enabled || !maintenance8 || !distinct ||
        !src.two_dimensional || !dst.two_dimensional || src.depth != 1 || dst.depth != 1 ||
        src.samples != 1 || dst.samples != 1 || src.depth_aspect == dst.depth_aspect ||
        src.stencil_aspect || dst.stencil_aspect || !src.transfer_src || !dst.transfer_dst ||
        !guest.width || !guest.height || !guest.layers || !guest.mips ||
        guest.mips > static_cast<std::uint32_t>(std::bit_width(std::max(guest.width, guest.height))) ||
        src.extent != guest || dst.extent != guest) {
        return false;
    }
    const auto src_bits = DepthTwinBits(src.format, src.depth_aspect);
    const auto dst_bits = DepthTwinBits(dst.format, dst.depth_aspect);
    return src_bits != 0 && src_bits == dst_bits && src_bits == guest_bits;
}

// Direct copies and the original staging path cover the identical complete
// mip/layer ranges. No resolution, layer or pixel is omitted.
template<class Emit>
constexpr void ForEachDepthTwinMip(DepthTwinExtent extent, Emit&& emit) {
    for (std::uint32_t mip = 0; mip < extent.mips; ++mip) {
        const auto width = mip < 32 ? std::max(extent.width >> mip, 1u) : 1u;
        const auto height = mip < 32 ? std::max(extent.height >> mip, 1u) : 1u;
        emit(mip, width, height, extent.layers);
    }
}

// The original staged route needs a four-byte-aligned buffer offset per depth
// subresource, even when a small 16-bit mip ends at a two-byte boundary.
constexpr std::uint64_t DepthTwinStagedOffset(std::uint64_t offset) {
    return (offset + 3) & ~std::uint64_t{3};
}

constexpr std::uint64_t DepthTwinPayloadBytes(DepthTwinExtent extent, std::uint32_t texel) {
    std::uint64_t bytes = 0;
    ForEachDepthTwinMip(extent, [&](auto, auto width, auto height, auto layers) {
        bytes += std::uint64_t(width) * height * layers * texel;
    });
    return bytes;
}

} // namespace Native
