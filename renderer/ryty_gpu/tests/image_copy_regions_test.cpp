// SPDX-License-Identifier: GPL-2.0-or-later
#include "ryty_gpu/native/rhi/image_copy_regions.h"

#include <cassert>
#include <iostream>
#include <random>
#include <type_traits>
#include <vector>

namespace {
using namespace Native::Rhi;

struct Layout {
    struct { u32 levels, layers; } resources;
    struct { u32 width, height, depth; } size;
    struct { bool is_volume, is_depth; } props;
    struct Mip { u32 size; u16 pitch, height; u32 offset; };
    std::array<Mip, InlineCopyRegionCount> mips_layout;
};

// Same fields as the Vulkan copy structure, with a mock aspect conversion.
struct BackendRegion {
    u64 bufferOffset;
    u32 bufferRowLength, bufferImageHeight;
    struct { u32 aspectMask, mipLevel, baseArrayLayer, layerCount; } imageSubresource;
    struct { s32 x, y, z; } imageOffset;
    struct { u32 width, height, depth; } imageExtent;
};

u32 Aspect(u8 aspect) { return u32(aspect) << 8; }

bool Equal(const BufferImageCopy& a, const BufferImageCopy& b) {
    return a.buffer_offset == b.buffer_offset && a.buffer_row_texels == b.buffer_row_texels &&
           a.buffer_image_rows == b.buffer_image_rows && a.mip == b.mip &&
           a.base_layer == b.base_layer && a.layers == b.layers &&
           a.offset == b.offset && a.extent == b.extent && a.aspect == b.aspect;
}

void CheckEncoding(const BufferImageCopy& a, const BackendRegion& b) {
    assert(a.buffer_offset == b.bufferOffset && a.buffer_row_texels == b.bufferRowLength);
    assert(a.buffer_image_rows == b.bufferImageHeight);
    assert(Aspect(a.aspect) == b.imageSubresource.aspectMask);
    assert(a.mip == b.imageSubresource.mipLevel && a.base_layer == b.imageSubresource.baseArrayLayer);
    assert(a.layers == b.imageSubresource.layerCount);
    assert(a.offset[0] == b.imageOffset.x && a.offset[1] == b.imageOffset.y &&
           a.offset[2] == b.imageOffset.z);
    assert(a.extent[0] == b.imageExtent.width && a.extent[1] == b.imageExtent.height &&
           a.extent[2] == b.imageExtent.depth);
}

// An independent copy of the old algorithm, including its post-build offset pass
// and capacity growth. Count the actual allocation points of its two vectors.
std::vector<BufferImageCopy> Legacy(const Layout& info, u64 base, std::size_t& allocations) {
    std::vector<BufferImageCopy> copies;
    for (u32 m = 0; m < info.resources.levels; ++m) {
        const auto& layout = info.mips_layout[m];
        const auto w = std::max(info.size.width >> m, 1u);
        const auto h = std::max(info.size.height >> m, 1u);
        const auto d = info.props.is_volume ? std::max(info.size.depth >> m, 1u) : 1u;
        if (copies.size() == copies.capacity()) ++allocations;
        copies.push_back({
            .buffer_offset = layout.offset,
            .buffer_row_texels = layout.pitch,
            .buffer_image_rows = layout.height,
            .mip = m, .base_layer = 0, .layers = info.resources.layers,
            .extent = {layout.pitch ? std::min<u32>(layout.pitch, w) : w,
                       layout.height ? std::min<u32>(layout.height, h) : h, d},
            .aspect = static_cast<u8>(info.props.is_depth ? AspectDepth : AspectColor),
        });
    }
    for (auto& copy : copies) copy.buffer_offset += base;
    return copies;
}

void CheckMipLists() {
    static_assert(std::is_convertible_v<CopyRegionList<BufferImageCopy>&&,
                                        std::span<const BufferImageCopy>>);
    const auto empty = BuildMipCopyRegions(Layout{});
    assert(empty.empty() && empty.is_inline());

    std::mt19937 rng(922);
    auto next = [&]() { return static_cast<u32>(rng()); };
    std::size_t old_allocations = 0, new_allocations = 0;
    for (u32 i = 0; i < 10000; ++i) {
        Layout info{};
        info.resources = {1 + i % 16, 1 + next() % 64};
        info.size = {1 + next() % 16384, 1 + next() % 16384, 1 + next() % 1024};
        info.props = {bool(i & 1), bool(i & 2)};
        for (auto& mip : info.mips_layout) {
            mip = {next(), static_cast<u16>(next() % 32768), static_cast<u16>(next() % 32768), next()};
        }
        if (i % 3 == 0) {
            info.mips_layout[i % 16].pitch = 0;
            info.mips_layout[i % 16].height = 0;
        }
        const u64 base = i % 2 ? (u64(next()) << 32) | next() : 0;
        const auto legacy = Legacy(info, base, old_allocations);
        // Legacy backend reserved once for every non-empty list.
        if (!legacy.empty()) ++old_allocations;
        const auto copies = BuildMipCopyRegions(info, base);
        const auto backend = EncodeBufferImageCopies<BackendRegion>(copies, Aspect);
        new_allocations += !copies.is_inline() + !backend.is_inline();
        assert(copies.size() == legacy.size() && backend.size() == copies.size());
        for (std::size_t j = 0; j < legacy.size(); ++j) {
            assert(Equal(legacy[j], copies[j]));
            CheckEncoding(legacy[j], backend[j]);
        }
    }
    assert(new_allocations == 0);
    std::cout << "10000 mip upload/download lists: " << old_allocations
              << " -> " << new_allocations << " descriptor-storage heap allocations\n";
}

void CheckArbitraryRegions() {
    for (const std::size_t n : {0u, 1u, 16u, 17u, 64u, 257u}) {
        std::vector<BufferImageCopy> input(n);
        for (std::size_t i = 0; i < n; ++i) {
            auto& r = input[i];
            r.buffer_offset = (u64(1) << 40) + i * 1024;
            r.buffer_row_texels = static_cast<u32>(i * 4);
            r.buffer_image_rows = static_cast<u32>(i + 1);
            r.mip = static_cast<u32>(i % 16);
            r.base_layer = static_cast<u32>(i * 2);
            r.layers = 2;
            r.offset = {-1, 2, static_cast<s32>(i)};
            r.extent = {4, 8, 16};
            r.aspect = static_cast<u8>(1 + i % 7);
        }
        const auto backend = EncodeBufferImageCopies<BackendRegion>(input, Aspect);
        assert(backend.size() == n && backend.is_inline() == (n <= InlineCopyRegionCount));
        for (std::size_t i = 0; i < n; ++i) CheckEncoding(input[i], backend[i]);
        // Verify both no-copy heap ownership transfer and inline move lifetime.
        auto moved = EncodeBufferImageCopies<BackendRegion>(input, Aspect);
        auto result = std::move(moved);
        assert(result.size() == n);
        for (std::size_t i = 0; i < n; ++i) CheckEncoding(input[i], result[i]);
    }
    std::cout << "0..16 inline and 17/64/257-region heap fallback: exact fields and order\n";
}
}

int main() {
    CheckMipLists();
    CheckArbitraryRegions();
}
