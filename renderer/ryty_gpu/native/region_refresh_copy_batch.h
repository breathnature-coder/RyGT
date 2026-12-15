// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace Native {
// PERF-SGT-909: one destination, ordered disjoint destination spans per
// phase. Keep source order, combine adjacent spans, and emit a bounded array
// per source buffer. Callers must separate overlapping phases with a barrier.
template<class Source, class Copy, std::size_t Capacity = 64>
class RegionRefreshCopyBatch {
    static_assert(Capacity > 0);
public:
    template<class Emit>
    void Add(Source source, Copy copy, Emit&& emit) {
        if (copy.size == 0) return;
        if (count != 0) {
            auto& last = ranges[count - 1];
            const bool ordered = copy.dstOffset >= last.dstOffset &&
                                 copy.dstOffset - last.dstOffset >= last.size;
            if (source == current && ordered) {
                const bool adjacent = copy.dstOffset - last.dstOffset == last.size &&
                    copy.srcOffset >= last.srcOffset &&
                    copy.srcOffset - last.srcOffset == last.size;
                if (adjacent && copy.size <= std::numeric_limits<std::uint64_t>::max() - last.size) {
                    last.size += copy.size;
                    return;
                }
                if (count < Capacity) {
                    ranges[count++] = copy;
                    return;
                }
            }
            // A source change, unordered destinations or a full batch must
            // never cause a span to disappear or be reordered.
            Flush(emit);
        }
        current = source;
        ranges[count++] = copy;
    }

    template<class Emit>
    void Flush(Emit&& emit) {
        if (count == 0) return;
        emit(current, std::span<const Copy>{ranges.data(), count});
        count = 0;
    }

    template<class Emit, class Barrier>
    void FinishBase(bool has_overlays, Emit&& emit, Barrier&& barrier) {
        Flush(emit);
        if (has_overlays) barrier();
    }

private:
    Source current{};
    std::array<Copy, Capacity> ranges{};
    std::size_t count{};
};
}
