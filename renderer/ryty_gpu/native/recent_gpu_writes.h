// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "ryty_gpu/native/page_download_ranges.h"

namespace Native {
// PERF-SGT-903: exact recent GPU-writer history for the compute prefix snapshot proof.
// Caller serializes both methods, as for the original page map and range vector.
// Inputs are valid guest address ranges (no wrapping end, nonempty queries).
// Small writes mark whole 16 KiB pages; large writes retain exact byte coverage.
// Neither a memo hit nor range coalescing can remove a writer from the proof.
class RecentGpuWrites {
    using U64 = std::uint64_t;
    static constexpr U64 Large = 16 * 1024 * 1024;
    static constexpr U64 PageShift = 14;
    struct SpanMemo {
        U64 first = ~U64{0};
        U64 last = 0;
    };
    struct FrameRanges {
        U64 frame;
        std::vector<PageDownloadRange> ranges;
    };
    std::unordered_map<U64, U64> pages;
    std::vector<FrameRanges> large;
    std::array<SpanMemo, 64> memo{};
    U64 pruned = 0, pages_pruned = 0;

public:
    void Note(U64 frame, U64 address, U64 size) {
        if (!size) return;
        if (frame != pruned) PrepareFrame(frame);
        const U64 end = address + size;
        if (size > Large) {
            NoteLarge(frame, address, end);
            return;
        }
        const U64 first = address >> PageShift, last = (end - 1) >> PageShift;
        if (first == last) {
            pages[first] = frame;
            return;
        }
        // Spread even regularly aligned ranges, and validate the full key.
        // Only multi-page writes use the memo: avoid overhead on single-page writes.
        auto& entry = memo[(first ^ (first >> 6) ^ (first >> 12)) & (memo.size() - 1)];
        if (entry.first == first && entry.last >= last) return;
        for (U64 page = first; page <= last; ++page) pages[page] = frame;
        entry = {first, last};
    }

    bool WroteLately(U64 frame, U64 address, U64 size) const {
        const U64 end = address + size;
        for (U64 page = address >> PageShift; page <= (end - 1) >> PageShift; ++page) {
            const auto it = pages.find(page);
            if (it != pages.end() && it->second + 4 >= frame) return true;
        }
        return !large.empty() && LargeWroteLately(frame, address, end);
    }

private:
    // Frame transitions are infrequent. Preserve the original prune policy,
    // including out-of-order frames, without putting it on every page update.
#if defined(_MSC_VER)
    __declspec(noinline)
#elif defined(__GNUC__)
    __attribute__((noinline))
#endif
    void PrepareFrame(U64 frame) {
        // The page map overwrites stamps; a memo cannot cross a frame transition.
        memo.fill(SpanMemo{});
        if (frame >= pages_pruned + 64 || frame < pages_pruned) {
            pages_pruned = frame;
            std::erase_if(pages, [&](const auto& p) { return p.second + 4 < frame; });
        }
        pruned = frame;
        std::erase_if(large, [&](const auto& w) { return w.frame + 4 < frame; });
    }

#if defined(_MSC_VER)
    __declspec(noinline)
#elif defined(__GNUC__)
    __attribute__((noinline))
#endif
    void NoteLarge(U64 frame, U64 address, U64 end) {
        // Queries ask whether ANY write overlapped: the union within one frame
        // is equivalent and avoids retaining repeated large writes.
        auto it = std::find_if(large.begin(), large.end(),
                               [&](const auto& w) { return w.frame == frame; });
        if (it == large.end()) {
            large.push_back({frame, {}});
            it = large.end() - 1;
        }
        AddPageDownloadRange(it->ranges, address, end);
    }

    // The query normally examines just one page. Keep the large-range
    // search out of that hot path even in a non-LTO build.
#if defined(_MSC_VER)
    __declspec(noinline)
#elif defined(__GNUC__)
    __attribute__((noinline))
#endif
    bool LargeWroteLately(U64 frame, U64 address, U64 end) const {
        for (const auto& w : large) {
            if (w.frame + 4 < frame) continue;
            const auto it = std::lower_bound(w.ranges.begin(), w.ranges.end(), address,
                [](const PageDownloadRange& range, U64 value) { return range.second <= value; });
            if (it != w.ranges.end() && it->first < end) return true;
        }
        return false;
    }
};
} // namespace Native
