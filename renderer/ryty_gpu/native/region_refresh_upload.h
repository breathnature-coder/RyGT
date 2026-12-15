// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace Native {
// PERF-SGT-911: reserve a bounded slice of the stream's upload chunk for
// several dirty pages. Zero-size entries need no CPU upload. The per-page
// offsets preserve Allocate's minimum 16-byte alignment.
struct RegionRefreshUploadGroup {
    std::size_t first{}, end{}, pages{};
    std::uint64_t bytes{};
};
template<class Size>
RegionRefreshUploadGroup PlanRegionRefreshUploadGroup(
    std::size_t first, std::size_t count, std::uint64_t limit, Size&& size) {
    while (first < count && size(first) == 0) ++first;
    RegionRefreshUploadGroup group{first, first, 0, 0};
    while (group.end < count) {
        const auto n = size(group.end);
        if (!n) {
            ++group.end;
            continue;
        }
        if (group.bytes > UINT64_MAX - 15) break;
        const auto offset = (group.bytes + 15) & ~std::uint64_t{15};
        if (offset > limit || n > limit - offset) break;
        group.bytes = offset + n;
        ++group.pages;
        ++group.end;
    }
    return group;
}
template<class Size, class Assign>
void VisitRegionRefreshUploadGroup(const RegionRefreshUploadGroup& group, Size&& size,
                                   Assign&& assign) {
    std::uint64_t used = 0;
    for (auto i = group.first; i < group.end; ++i) {
        const auto n = size(i);
        if (!n) continue;
        const auto offset = (used + 15) & ~std::uint64_t{15};
        assign(i, offset, n);
        used = offset + n;
    }
}

// Only populate mapped upload bytes a GPU copy will consume. Round writes
// outward to page-relative 64-byte spans (never outside that page's allocation)
// to avoid numerous tiny writes to write-combined upload memory. GPU copy
// offsets and lengths must NOT be rounded by this helper.
struct RegionRefreshStageSpan {
    std::uint64_t offset{}, bytes{};
};
constexpr RegionRefreshStageSpan RegionRefreshStageRange(
    std::uint64_t page_bytes, std::uint64_t offset, std::uint64_t bytes) {
    if (!bytes || page_bytes > 4096 || offset > page_bytes || bytes > page_bytes - offset)
        return {};
    const auto first = offset & ~std::uint64_t{63};
    const auto last = (std::min)(page_bytes, (offset + bytes + 63) & ~std::uint64_t{63});
    return {first, last - first};
}
}
