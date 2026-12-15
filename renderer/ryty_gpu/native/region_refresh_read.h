// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace Native {
// PERF-SGT-912: read consecutive selected pages with a single guarded copy.
// Both preflight and post-watch callers use this independently. A failed
// bulk read may have filled only a prefix: retry from the first page, never
// publish any unverified prefix. Remapped pages retain the original per-page
// zero-on-fault policy, without making ordinary pages silently zero-filled.
template<class Address, class Selected, class AllowZero, class Copy, class Zero,
         class Finish, class Retry>
bool ReadRegionRefreshPages(std::span<const Address> pages, Address region_end,
    std::size_t max_pages, Selected&& selected, AllowZero&& allow_zero,
    Copy&& copy, Zero&& zero, Finish&& finish, Retry&& retry) {
    constexpr std::uint64_t Page = 4096;
    max_pages = std::max<std::size_t>(1, max_pages);
    auto page_bytes = [&](std::size_t i) -> std::uint64_t {
        return pages[i] >= region_end ? 0 : (std::min)(Page, std::uint64_t(region_end - pages[i]));
    };
    auto read_one = [&](std::size_t i) {
        const auto bytes = page_bytes(i);
        if (!bytes) return false;
        if (!copy(i, pages[i], bytes)) {
            if (!allow_zero(i)) return false;
            zero(i, bytes);
        }
        finish(i, bytes);
        return true;
    };
    for (std::size_t i = 0; i < pages.size();) {
        if (!selected(i)) { ++i; continue; }
        if (!page_bytes(i)) return false;
        std::size_t end = i + 1;
        // Potentially remapped/unreadable pages remain single-page probes.
        if (!allow_zero(i)) {
            while (end < pages.size() && end - i < max_pages &&
                   page_bytes(end - 1) == Page && selected(end) && !allow_zero(end) &&
                   pages[end] > pages[end - 1] && pages[end] - pages[end - 1] == Page &&
                   page_bytes(end) != 0)
                ++end;
        }
        if (end == i + 1) {
            if (!read_one(i)) return false;
        } else {
            const auto bytes = std::uint64_t(pages[end - 1] - pages[i]) + page_bytes(end - 1);
            if (copy(i, pages[i], bytes)) {
                for (auto j = i; j < end; ++j) finish(j, page_bytes(j));
            } else {
                retry();
                for (auto j = i; j < end; ++j) {
                    if (!read_one(j)) return false;
                }
            }
        }
        i = end;
    }
    return true;
}

template<std::size_t N>
inline bool RegionRefreshWordsEqual(const std::uint8_t* a, const std::uint8_t* b) {
    static_assert(N % sizeof(std::uint64_t) == 0);
    std::array<std::uint64_t, N / sizeof(std::uint64_t)> x, y;
    std::memcpy(x.data(), a, N);
    std::memcpy(y.data(), b, N);
    std::uint64_t difference = 0;
    for (std::size_t i = 0; i < x.size(); ++i) difference |= x[i] ^ y[i];
    return difference == 0;
}

// The same 16-byte changed pieces and <64-byte gap joining as PERF-GTS-390.
// An equal 64-byte block contains four equal pieces and may be skipped. Dense
// change streaks turn off the extra block checks, limiting their overhead.
template<bool SkipBlocks, class Emit>
std::uint64_t VisitRegionRefreshChangedRuns(const std::uint8_t* now,
    const std::uint8_t* before, std::uint64_t bytes, Emit&& emit) {
    constexpr std::uint64_t Piece = 16, Block = 64;
    if (!bytes || std::memcmp(now, before, bytes) == 0) return 0;
    std::uint64_t run_begin = 0, run_end = 0, changed = 0;
    bool in_run = false;
    unsigned unequal_streak = 0;
    for (std::uint64_t at = 0; at < bytes;) {
        if constexpr (SkipBlocks) {
            if (unequal_streak < 8 && at % Block == 0 && bytes - at >= Block) {
                if (RegionRefreshWordsEqual<Block>(now + at, before + at)) {
                    at += Block;
                    unequal_streak = 0;
                    continue;
                }
                ++unequal_streak;
            }
        }
        const auto n = (std::min)(Piece, bytes - at);
        const bool same = n == Piece ? RegionRefreshWordsEqual<Piece>(now + at, before + at)
                                     : std::memcmp(now + at, before + at, n) == 0;
        if (!same) {
            if (in_run && at - run_end < Block) {
                run_end = at + n;
            } else {
                if (in_run) {
                    emit(run_begin, run_end - run_begin);
                    changed += run_end - run_begin;
                }
                in_run = true;
                run_begin = at;
                run_end = at + n;
            }
        }
        at += n;
    }
    if (in_run) {
        emit(run_begin, run_end - run_begin);
        changed += run_end - run_begin;
    }
    return changed;
}
}
