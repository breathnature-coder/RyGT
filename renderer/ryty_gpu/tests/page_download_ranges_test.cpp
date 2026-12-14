// SPDX-License-Identifier: GPL-2.0-or-later
// PERF-SGT-902: check exact coverage, gaps, ordering, and merging against the release.
#include "ryty_gpu/native/page_download_ranges.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <bitset>
#include <chrono>
#include <cstdio>
#include <limits>
#include <string_view>

using Native::PageDownloadRange;
using Ranges = std::vector<PageDownloadRange>;
using U64 = std::uint64_t;

// The release's original implementation, retained solely as a test oracle.
static void Original(Ranges& ranges, U64 begin, U64 end) {
    if (begin >= end) return;
    auto it = ranges.begin();
    while (it != ranges.end() && it->second < begin) ++it;
    while (it != ranges.end() && it->first <= end) {
        begin = std::min(begin, it->first);
        end = std::max(end, it->second);
        it = ranges.erase(it);
    }
    ranges.insert(it, {begin, end});
}

static void Check(const Ranges& ranges, const std::bitset<4096>& expected) {
    U64 previous = 0;
    bool first = true;
    std::bitset<4096> observed;
    for (const auto& [lo, hi] : ranges) {
        assert(lo < hi && hi <= 4096);
        assert(first || previous < lo);
        first = false;
        previous = hi;
        for (U64 i = lo; i < hi; ++i) observed.set(i);
    }
    assert(observed == expected);
}

static void Validate() {
    Ranges actual, baseline;
    std::bitset<4096> expected;
    const auto insert = [&](U64 lo, U64 hi) {
        Original(baseline, lo, hi);
        Native::AddPageDownloadRange(actual, lo, hi);
        for (U64 i = lo; i < hi; ++i) expected.set(i);
        assert(actual == baseline);
        Check(actual, expected);
    };

    insert(16, 24); insert(8, 12); insert(12, 16);
    insert(30, 38); insert(40, 48); insert(38, 40);
    insert(9, 10); insert(15, 30); insert(1, 2);
    insert(0, 1); insert(2, 3); insert(3, 3); insert(9, 3);
    insert(4095, 4096);
    assert(expected.count() == 44);
    // Each sequence models rows copied into a page; many leave unwritten pitch
    // padding; others overlap, repeat, or arrive out of order.
    U64 rng = 0x9fb2e7e;
    const auto random = [&]() {
        rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
        return rng;
    };
    for (unsigned batch = 0; batch < 2000; ++batch) {
        actual.clear(); baseline.clear(); expected.reset();
        for (unsigned row = 0; row < 256; ++row) {
            const U64 r = random();
            const U64 a = (r >> 12) % 4096;
            const U64 b = std::min<U64>(4096, a + ((r >> 36) % 129));
            if (row % 23 == 0) insert(b, a);
            else insert(a, b);
        }
    }
    constexpr auto end = std::numeric_limits<U64>::max();
    actual.clear(); baseline.clear();
    for (auto [a,b] : std::array<PageDownloadRange,6>{
         {{end-40,end-20},{end-18,end-4},{end-20,end-18},{end-4,end},
          {end-60,end-50},{end-50,end-40}}}) {
        Native::AddPageDownloadRange(actual,a,b);
        Original(baseline,a,b);
        assert(actual==baseline);
    }
    assert((actual==Ranges{{end-60,end}}));
}

template<void (*Insert)(Ranges&,U64,U64)>
static double Bench(unsigned mode) {
    Ranges ranges;
    ranges.reserve(128);
    U64 checksum=0;
    constexpr unsigned iterations=100000;
    const auto start=std::chrono::steady_clock::now();
    for (unsigned page=0;page<iterations;++page) {
        ranges.clear();
        for (unsigned i=0;i<64;++i) {
            U64 lo;
            if (mode==0) lo=i*64;
            else if (mode==1) lo=i*64;
            else if (mode==2) lo=(63-i)*64;
            else lo=((i*37+page)%64)*64;
            Insert(ranges,lo,lo+(mode==0?64:48));
        }
        for (const auto& r : ranges) checksum+=r.second-r.first;
    }
    const auto elapsed=std::chrono::duration<double,std::nano>(
        std::chrono::steady_clock::now()-start).count()/(iterations*64);
    std::printf("mode=%u checksum=%llu ns/insert=%.2f\n",mode,
        static_cast<unsigned long long>(checksum),elapsed);
    return elapsed;
}
int main(int argc,char** argv) {
    Validate();
    std::puts("PASS: 512,000 randomized intervals, exact per-byte union; gaps and uint64 boundaries preserved");
    if (argc==2 && std::string_view(argv[1])=="--bench") {
        for (unsigned mode=0;mode<4;++mode) {
            std::array<double,5> old{},now{};
            for(unsigned i=0;i<5;++i) {
                old[i]=Bench<Original>(mode);
                now[i]=Bench<Native::AddPageDownloadRange>(mode);
            }
            std::sort(old.begin(),old.end());std::sort(now.begin(),now.end());
            std::printf("MEDIAN mode=%u original=%.2f optimized=%.2f ns\n",mode,old[2],now[2]);
        }
    }
}
