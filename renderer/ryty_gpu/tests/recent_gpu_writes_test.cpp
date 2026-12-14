// SPDX-License-Identifier: GPL-2.0-or-later
#include "ryty_gpu/native/recent_gpu_writes.h"

#include <cassert>
#include <chrono>
#include <cstring>
#include <iostream>
#include <random>
#include <tuple>

using U64 = std::uint64_t;
using Native::RecentGpuWrites;
static constexpr U64 KiB = 1024, MiB = 1024 * KiB;

// The PERF-SGT-247 implementation before PERF-SGT-903, kept as an oracle.
struct Original {
    std::unordered_map<U64, U64> pages;
    std::vector<std::tuple<U64, U64, U64>> ranges;
    U64 pruned = 0, page_pruned = 0;
    void Note(U64 frame, U64 address, U64 size) {
        if (!size) return;
        if (frame != pruned) {
            if (frame >= page_pruned + 64 || frame < page_pruned) {
                page_pruned = frame;
                std::erase_if(pages, [&](const auto& p) { return p.second + 4 < frame; });
            }
            pruned = frame;
            std::erase_if(ranges, [&](const auto& w) { return std::get<0>(w) + 4 < frame; });
        }
        if (size > 16 * MiB) {
            ranges.emplace_back(frame, address, address + size);
            return;
        }
        for (U64 page = address >> 14; page <= (address + size - 1) >> 14; ++page)
            pages[page] = frame;
    }
    bool WroteLately(U64 frame, U64 address, U64 size) const {
        for (U64 page = address >> 14; page <= (address + size - 1) >> 14; ++page) {
            const auto it = pages.find(page);
            if (it != pages.end() && it->second + 4 >= frame) return true;
        }
        return std::ranges::any_of(ranges, [&](const auto& w) {
            return std::get<0>(w) + 4 >= frame && std::get<1>(w) < address + size &&
                   address < std::get<2>(w);
        });
    }
};

static void Verify() {
    RecentGpuWrites test;
    Original ref;
    auto note = [&](U64 f, U64 a, U64 n) { test.Note(f, a, n); ref.Note(f, a, n); };
    auto check = [&](U64 f, U64 a, U64 n) {
        assert(test.WroteLately(f, a, n) == ref.WroteLately(f, a, n));
    };
    const U64 base = 0x100000000ull;
    note(1, base + 1, 2);
    note(1, base + 32 * MiB, 16 * MiB);
    check(1, base + 48 * MiB, 1);
    note(1, base + 32 * MiB, 16 * MiB + 1);
    check(1, base + 48 * MiB, 1);
    assert(test.WroteLately(5, base + 16 * KiB - 1, 1));
    assert(!test.WroteLately(6, base, 1));
    assert(!test.WroteLately(1, base + 16 * KiB, 1));
    note(2, base + 64 * MiB + 365, 20 * MiB);
    note(2, base + 84 * MiB + 365, 20 * MiB);
    note(2, base + 110 * MiB, 20 * MiB);
    assert(!test.WroteLately(2, base + 64 * MiB + 364, 1));
    assert(test.WroteLately(2, base + 84 * MiB + 365, 1));
    assert(!test.WroteLately(2, base + 105 * MiB, 1));
    assert(!test.WroteLately(7, base + 85 * MiB, 1));
    // Same-frame containment, hash collisions, large overlaps and backward frame transitions.
    for (U64 f : {2, 3, 67, 4, 68, 0, 130}) {
        for (U64 i = 0; i < 256; ++i) {
            U64 a = base + i * 16 * KiB;
            note(f, a, 48 * KiB);
            note(f, a + 1, 32 * KiB - 1);
            note(f, a, 96 * KiB);
            check(f, a, 4 * KiB);
        }
    }
    std::mt19937_64 rng(903);
    U64 f = 130;
    constexpr int iterations = 200000;
    for (int i = 0; i < iterations; ++i) {
        if (i % 100 == 0) {
            f = i % 1700 == 0 ? f / 2 : f + 1 + rng() % 5;
        }
        const U64 a = base + rng() % (256 * MiB);
        const U64 n = (i % 19 == 0) ? 16 * MiB + 1 + rng() % (32 * MiB) :
                      (i % 7 == 0) ? 1 + rng() % (1024 * KiB) : 1 + rng() % (16 * KiB);
        note(f, a, n);
        if (i % 3 == 0) note(f, a, n); // repeated writer
        if (i % 11 == 0) note(f, a, n / 2); // contained writer
        for (U64 qf : {f, f + 4, f + 5, f + 65}) {
            check(qf, a, 4 * KiB);
            check(qf, base + rng() % (320 * MiB), 1 + rng() % (64 * KiB));
        }
    }
    std::cout << "recent GPU write history: 200000 mixed writes, 1600000+ oracle queries passed\n";
}

template<class History> static double Bench(int mode) {
    History history;
    constexpr U64 base = 0x200000000ull;
    constexpr int frames = 160, writes = 512;
    U64 hits = 0;
    auto start = std::chrono::steady_clock::now();
    for (int f = 0; f < frames; ++f) {
        for (int i = 0; i < writes; ++i) {
            U64 a, n;
            switch (mode) {
                case 0: a = base + U64(i % 8) * MiB; n = 512 * KiB; break;
                case 1: a = base + U64(i) * 16 * KiB; n = 4 * KiB; break;
                case 2: a = base + U64(i % 8) * 32 * MiB; n = 24 * MiB; break;
                case 3: a = base + U64(i) * 128 * KiB; n = 64 * KiB; break;
                default:
                    if (i % 8 == 0) { a = base + U64(i % 16) * MiB; n = 512 * KiB; }
                    else { a = base + U64(i) * 16 * KiB; n = 4 * KiB; }
                    break;
            }
            history.Note(f, a, n);
            // Both positive and negative reads of the exact same queries.
            hits += history.WroteLately(f, a, 4 * KiB);
            hits += history.WroteLately(f, base + 512 * MiB, 4 * KiB);
        }
    }
    const auto end = std::chrono::steady_clock::now();
    assert(hits == frames * writes);
    return std::chrono::duration<double, std::nano>(end - start).count() / (frames * writes);
}

int main(int argc, char** argv) {
    Verify();
    if (argc > 1 && std::strcmp(argv[1], "--bench") == 0) {
        const char* names[] = {"repeated 512 KiB", "disjoint single page", "repeated 24 MiB",
                               "disjoint 64 KiB", "mixed 1/8 repeated 512 KiB"};
        for (int m = 0; m < 5; ++m) {
            std::array<double, 5> a{}, b{};
            for (int i = 0; i < 5; ++i) {
                if (i % 2 == 0) { a[i] = Bench<Original>(m); b[i] = Bench<RecentGpuWrites>(m); }
                else { b[i] = Bench<RecentGpuWrites>(m); a[i] = Bench<Original>(m); }
            }
            std::sort(a.begin(), a.end()); std::sort(b.begin(), b.end());
            std::cout << names[m] << ": " << a[2] << " -> " << b[2] << " ns/write+2 queries\n";
        }
    }
}
