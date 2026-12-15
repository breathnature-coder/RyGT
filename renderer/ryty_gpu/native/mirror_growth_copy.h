// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "ryty_gpu/native/region_init_gaps.h"

namespace Native {
// PERF-SGT-908: partition a growing mirror into immutable old-buffer spans
// and host-imported gaps. Reject malformed plans rather than leave holes.
struct MirrorGrowthCopyPlan {
    std::vector<RegionInitRange> local;
    std::vector<RegionInitRange> guest;
    std::uint64_t local_bytes{};
};

inline MirrorGrowthCopyPlan PlanMirrorGrowthCopies(
    std::uint64_t begin, std::uint64_t end, std::span<const RegionInitRange> clean) {
    MirrorGrowthCopyPlan plan;
    if (begin >= end || begin % 4096 || end % 4096 || clean.empty()) return plan;
    auto cursor = begin;
    for (const auto range : clean) {
        if (range.begin < cursor || range.end <= range.begin || range.end > end ||
            range.begin % 4096 || range.end % 4096) return {};
        cursor = range.end;
    }
    plan.local.assign(clean.begin(), clean.end());
    cursor = begin;
    for (const auto range : clean) {
        if (cursor < range.begin) plan.guest.push_back({cursor, range.begin});
        cursor = range.end;
        plan.local_bytes += range.end - range.begin;
    }
    if (cursor < end) plan.guest.push_back({cursor, end});
    return plan;
}

// Imported views are visited in ascending guest address order. Clip the
// guest gaps to each view; the cursor carries a spanning gap to the next view.
template<class Emit>
void VisitGuestMirrorPart(const MirrorGrowthCopyPlan& plan, std::size_t& cursor,
                          std::uint64_t begin, std::uint64_t end, Emit&& emit) {
    while (cursor < plan.guest.size()) {
        const auto gap = plan.guest[cursor];
        if (gap.begin >= end) break;
        const auto lo = std::max(begin, gap.begin);
        const auto hi = std::min(end, gap.end);
        if (lo < hi) emit(lo, hi);
        if (gap.end > end) break;
        ++cursor;
    }
}
}
