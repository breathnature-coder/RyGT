// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>
namespace Native {
using PageDownloadRange = std::pair<std::uint64_t, std::uint64_t>;
inline void AddPageDownloadRange(std::vector<PageDownloadRange>& ranges,
                                 std::uint64_t begin, std::uint64_t end) {
    if (begin >= end) return;
    // PERF-SGT-902: linear image readback adds rows in address order, often
    // into the same last interval. Do not erase/reinsert a contained interval
    // or move the vector for a simple extension. The ranges are sorted, disjoint
    // and non-adjacent; no unwritten padding can become part of the union.
    if (ranges.empty() || ranges.back().second < begin) {
        ranges.emplace_back(begin, end);
        return;
    }
    auto& tail = ranges.back();
    if (tail.first <= begin) {
        tail.second = std::max(tail.second, end);
        return;
    }
    // Reversed row order is common for some readbacks. The front insert
    // (or extension) requires no binary search.
    auto& head = ranges.front();
    if (end < head.first) {
        ranges.insert(ranges.begin(), {begin, end});
        return;
    }
    if (begin <= head.first && end <= head.second) {
        head.first = begin;
        return;
    }
    // Out-of-order rows: find the first range touching the new one by end.
    auto first = std::lower_bound(ranges.begin(), ranges.end(), begin,
        [](const PageDownloadRange& range, std::uint64_t value) {
            return range.second < value;
        });
    if (first->first > end) {
        ranges.insert(first, {begin, end});
        return;
    }
    const auto merged_begin = std::min(begin, first->first);
    auto merged_end = std::max(end, first->second);
    auto last = first + 1;
    while (last != ranges.end() && last->first <= merged_end) {
        merged_end = std::max(merged_end, last->second);
        ++last;
    }
    first->first = merged_begin;
    first->second = merged_end;
    // One shift at most, not one per overlapping range.
    if (last != first + 1) ranges.erase(first + 1, last);
}
}
