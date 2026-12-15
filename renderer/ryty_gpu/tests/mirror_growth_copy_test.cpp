// SPDX-License-Identifier: GPL-2.0-or-later
#include "ryty_gpu/native/mirror_growth_copy.h"
#include "video_core/renderer_vulkan/page_watch_tracker.h"
#include <cassert>
#include <cstdint>
#include <future>
#include <iostream>
#include <random>
#include <thread>

using Native::RegionInitRange;
constexpr std::uint64_t P = 4096;
constexpr std::uint64_t M = 1024 * 1024;

static void VerifyPlan(std::mt19937& random) {
    constexpr std::uint64_t begin = 17 * P, num_pages = 64, end = begin + num_pages * P;
    std::vector<RegionInitRange> clean;
    for (std::uint64_t i = 0; i < num_pages;) {
        if (random() % 3 == 0) {
            const auto n = std::min<std::uint64_t>(1 + random() % 7, num_pages - i);
            clean.push_back({begin + i * P, begin + (i + n) * P});
            i += n;
        } else ++i;
    }
    const auto plan = Native::PlanMirrorGrowthCopies(begin, end, clean);
    std::vector<std::uint8_t> source(num_pages * P), output(source.size()), writes(source.size());
    for (auto& b : source) b = static_cast<std::uint8_t>(random());
    auto emit = [&](std::uint64_t lo, std::uint64_t hi) {
        assert(lo >= begin && hi <= end && lo < hi);
        for (auto a = lo - begin; a < hi - begin; ++a) {
            assert(writes[a]++ == 0);
            output[a] = source[a];
        }
    };
    std::uint64_t local_bytes = 0, guest_bytes = 0;
    for (const auto span : plan.local) {
        emit(span.begin, span.end);
        local_bytes += span.end - span.begin;
    }
    std::size_t cursor = 0;
    for (auto lo = begin; lo < end;) {
        // Arbitrary 4-byte-aligned imported-view splits, including inside pages.
        const auto hi = std::min(end, lo + 4 * (1 + random() % (8 * P / 4)));
        if (plan.local.empty()) {
            emit(lo, hi);
            guest_bytes += hi - lo;
        } else {
            Native::VisitGuestMirrorPart(plan, cursor, lo, hi, [&](auto a, auto b) {
                emit(a, b);
                guest_bytes += b - a;
            });
        }
        lo = hi;
    }
    assert(local_bytes == plan.local_bytes && local_bytes + guest_bytes == end - begin);
    assert(output == source);
    assert(std::all_of(writes.begin(), writes.end(), [](auto count) { return count == 1; }));
}

static void CheckTracker() {
    Vulkan::PageWatchTracker tracker;
    const auto ignore = [](auto, auto) {};
    assert(!tracker.TryAllTracked(0, P));
    assert(tracker.Track(M - 2 * P, 3 * M + P, ignore) == 515);
    assert(tracker.TryAllTracked(M - 2 * P, 3 * M + P));
    assert(tracker.TryAllTracked(M, 3 * M));
    assert(tracker.TryAllTracked(M + 63 * P, M + 65 * P));
    assert(!tracker.TryAllTracked(M - 3 * P, M));
    assert(!tracker.TryAllTracked(M + 1, M + P));
    assert(!tracker.TryAllTracked(M, M));
    tracker.Untrack(M + 64 * P, M + 65 * P, ignore);
    assert(!tracker.TryAllTracked(M + 63 * P, M + 65 * P));
    assert(tracker.TryAllTracked(M + 65 * P, M + 66 * P));
    tracker.Track(M + 64 * P, M + 65 * P, ignore);
    tracker.ExcludeAndTrack(M + 7 * P, M + 8 * P, ignore);
    assert(!tracker.TryAllTracked(M, 2 * M));
    tracker.ClearExclusions(M + 7 * P, M + 8 * P);
    assert(tracker.TryAllTracked(M, 2 * M));

    std::promise<void> locked, release;
    auto have_lock = locked.get_future();
    auto allow_release = release.get_future();
    std::thread writer([&] {
        tracker.Track(9 * M, 9 * M + P, [&](auto, auto) {
            locked.set_value();
            allow_release.wait();
        });
    });
    have_lock.wait();
    assert(!tracker.TryAllTracked(9 * M, 9 * M + P));
    assert(tracker.TryAllTracked(M, M + P)); // unrelated shard
    release.set_value();
    writer.join();
    assert(tracker.TryAllTracked(9 * M, 9 * M + P));
}

int main() {
    const RegionInitRange overlap[]{{P, 3 * P}, {2 * P, 4 * P}};
    assert(Native::PlanMirrorGrowthCopies(0, 5 * P, overlap).local.empty());
    const RegionInitRange outside[]{{P, 6 * P}};
    assert(Native::PlanMirrorGrowthCopies(0, 5 * P, outside).local.empty());
    const RegionInitRange unaligned[]{{P + 4, 2 * P}};
    assert(Native::PlanMirrorGrowthCopies(0, 5 * P, unaligned).local.empty());
    const RegionInitRange retained[]{{0, 16 * M}, {16 * M, 56 * M}};
    const auto plan = Native::PlanMirrorGrowthCopies(0, 64 * M, retained);
    assert(plan.local_bytes == 56 * M && plan.guest.size() == 1);
    assert(plan.guest[0].begin == 56 * M && plan.guest[0].end == 64 * M);
    const RegionInitRange full[]{{P, 4 * P}};
    assert(Native::PlanMirrorGrowthCopies(P, 4 * P, full).guest.empty());
    const auto high = (~std::uint64_t{0}) & ~(P - 1);
    const RegionInitRange near_end[]{{high - 2 * P, high - P}};
    const auto wrap = Native::PlanMirrorGrowthCopies(high - 3 * P, high, near_end);
    assert(wrap.local_bytes == P && wrap.guest.size() == 2);
    CheckTracker();
    std::mt19937 random(908);
    for (int i = 0; i < 512; ++i) VerifyPlan(random);
    std::cout << "mirror growth: 512 byte-exact randomized partitions; 64 MiB case: 56 MiB local, 8 MiB host\n";
}
