// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Native {
// PERF-SGT-913: the recorder can prove that two full barriers are adjacent
// only on the same deferred list, in the same incarnation, with no intervening
// ring record (including controls). Direct/parallel/diagnostic paths may not
// provide this proof and must keep the original barrier.
struct FullBarrierReceipt {
    const void* ring{};
    const void* list{};
    std::uint64_t incarnation{};
    std::uint64_t position{};

    bool Matches(const void* r, const void* l, std::uint64_t serial,
                 std::uint64_t at) const noexcept {
        return r && l && ring == r && list == l && incarnation == serial &&
               position == at;
    }
    void Remember(const void* r, const void* l, std::uint64_t serial,
                  std::uint64_t at) noexcept {
        *this = {r, l, serial, at};
    }
    void Invalidate() noexcept { *this = {}; }
};

// The native images here have independent allocations. For extra conservatism
// require non-overlapping whole mip/layer subresources on BOTH sides; do not
// combine self-copies, unrecognized ranges or copies across source changes.
template<class Layers>
bool CopyLayersDisjoint(const Layers& a, const Layers& b) noexcept {
    if (!a.layerCount || !b.layerCount) return false;
    if (a.mipLevel != b.mipLevel) return true;
    const auto ae = std::uint64_t(a.baseArrayLayer) + a.layerCount;
    const auto be = std::uint64_t(b.baseArrayLayer) + b.layerCount;
    return ae <= b.baseArrayLayer || be <= a.baseArrayLayer;
}

template<class Image, class Copy, std::size_t Capacity = 16>
class ImageSubresourceCopyBatch {
    static_assert(Capacity > 0);
public:
    // PERF-SGT-918: exact duplicate copies already in the pending batch are
    // redundant when the caller proves that its source images are independent
    // and immutable until Flush. Keep the default strict for other callers.
    explicit ImageSubresourceCopyBatch(Image destination, bool deduplicate = false)
        : dst(destination), deduplicate(deduplicate) {}

    template<class Emit>
    bool Add(Image source, const Copy& copy, Emit&& emit) {
        if (source == dst || !copy.srcSubresource.layerCount || !copy.dstSubresource.layerCount) {
            Flush(emit);
            emit(source, std::span<const Copy>{&copy, 1});
            return true;
        }
        bool compatible = count && source == src && (count < Capacity || deduplicate);
        for (std::size_t i = 0; compatible && i < count; ++i) {
            if (!CopyLayersDisjoint(copies[i].srcSubresource, copy.srcSubresource) ||
                !CopyLayersDisjoint(copies[i].dstSubresource, copy.dstSubresource)) {
                // Both sides are disjoint within this pending batch. Thus an
                // exact match cannot have been overwritten by another region.
                if (deduplicate && copies[i] == copy) return false;
                compatible = false;
            }
        }
        if (!compatible || count == Capacity) Flush(emit);
        src = source;
        copies[count++] = copy;
        return true;
    }

    template<class Emit>
    void Flush(Emit&& emit) {
        if (!count) return;
        emit(src, std::span<const Copy>{copies.data(), count});
        count = 0;
    }

private:
    Image dst{}, src{};
    std::array<Copy, Capacity> copies{};
    std::size_t count{};
    bool deduplicate{};
};
} // namespace Native
