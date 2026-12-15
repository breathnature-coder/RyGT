// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>

#include "common/small_vector.h"
#include "common/types.h"

namespace Native::Rhi {

enum ImageAspect : u8 { AspectColor = 1, AspectDepth = 2, AspectStencil = 4 };

struct BufferImageCopy {
    u64 buffer_offset = 0;
    u32 buffer_row_texels = 0; ///< 0: tightly packed
    u32 buffer_image_rows = 0;
    u32 mip = 0;
    u32 base_layer = 0;
    u32 layers = 1;
    std::array<s32, 3> offset{};
    std::array<u32, 3> extent{1, 1, 1};
    u8 aspect = AspectColor;
};

// PERF-SGT-922: PS4 images have at most 16 mip levels. Keep both the RHI and
// Vulkan copy descriptions inline (no per-copy heap churn); larger general
// RHI region lists retain the complete ordered list using the heap fallback.
inline constexpr std::size_t InlineCopyRegionCount = 16;
template <typename Region>
using CopyRegionList = SmallVector<Region, InlineCopyRegionCount>;

// ImageInfo supplies immutable layout and extent information. Keep the old
// per-mip calculation and fold the caller's base buffer offset into it.
template <typename Info>
CopyRegionList<BufferImageCopy> BuildMipCopyRegions(const Info& info, u64 buffer_offset = 0) {
    CopyRegionList<BufferImageCopy> copies;
    copies.reserve(info.resources.levels);
    for (u32 m = 0; m < info.resources.levels; ++m) {
        const u32 width = std::max(info.size.width >> m, 1u);
        const u32 height = std::max(info.size.height >> m, 1u);
        const u32 depth = info.props.is_volume ? std::max(info.size.depth >> m, 1u) : 1u;
        const auto [mip_size, mip_pitch, mip_height, mip_offset] = info.mips_layout[m];
        copies.push_back({
            .buffer_offset = buffer_offset + mip_offset,
            .buffer_row_texels = mip_pitch,
            .buffer_image_rows = mip_height,
            .mip = m,
            .base_layer = 0,
            .layers = info.resources.layers,
            .extent = {mip_pitch ? std::min<u32>(mip_pitch, width) : width,
                       mip_height ? std::min<u32>(mip_height, height) : height, depth},
            .aspect = static_cast<u8>(info.props.is_depth ? AspectDepth : AspectColor),
        });
    }
    return copies;
}

// Destination is vk::BufferImageCopy in the backend. Parameterizing the
// structure allows a host-only test of the exact conversion, without a driver.
template <typename Destination, typename AspectConverter>
CopyRegionList<Destination> EncodeBufferImageCopies(std::span<const BufferImageCopy> regions,
                                                    AspectConverter to_aspect) {
    CopyRegionList<Destination> out;
    out.reserve(regions.size());
    for (const auto& region : regions) {
        out.push_back({
            .bufferOffset = region.buffer_offset,
            .bufferRowLength = region.buffer_row_texels,
            .bufferImageHeight = region.buffer_image_rows,
            .imageSubresource{
                .aspectMask = to_aspect(region.aspect),
                .mipLevel = region.mip,
                .baseArrayLayer = region.base_layer,
                .layerCount = region.layers,
            },
            .imageOffset{region.offset[0], region.offset[1], region.offset[2]},
            .imageExtent{region.extent[0], region.extent[1], region.extent[2]},
        });
    }
    return out;
}

} // namespace Native::Rhi
