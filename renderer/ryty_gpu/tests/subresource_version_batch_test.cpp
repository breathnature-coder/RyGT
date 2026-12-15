// SPDX-License-Identifier: GPL-2.0-or-later
#include "ryty_gpu/native/subresource_version_batch.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <random>
#include <unordered_map>
#include <vector>

namespace {
using U32 = std::uint32_t;
using U64 = std::uint64_t;

U64 LegacyVersion(std::span<const U64> versions, U64 whole, U32 layers, U32 mip, U32 layer) {
    const std::size_t at = std::size_t(mip) * layers + layer;
    if (versions.empty() || layer >= layers || at >= versions.size()) return whole;
    return versions[at];
}

void CheckRows() {
    std::mt19937 rng(919);
    for (std::size_t n = 0; n < 20000; ++n) {
        const U32 layers = rng() % 65;
        const U32 mip = rng() % 24;
        const U32 first = rng() % 96;
        const U64 whole = rng() % 32;
        const auto count = rng() % 65;
        std::vector<U64> versions(rng() % 1025);
        for (auto& v : versions) v = rng() % 32;
        std::array<U64, 64> out;
        Native::ReadSubresourceVersionRun(versions, whole, layers, mip, first,
                                          std::span{out}.first(count));
        for (std::size_t i = 0; i < count; ++i)
            assert(out[i] == LegacyVersion(versions, whole, layers, mip, first + U32(i)));
    }
    const std::array<U64, 4> v{0, 3, 7, 0};
    std::array<U64, 4> out;
    Native::ReadSubresourceVersionRun(v, 9, 4, 0, 0, out);
    assert(out == v); // explicit zero differs from fallback
    Native::ReadSubresourceVersionRun(v, 9, 4, 0, 2, out);
    assert((out == std::array<U64, 4>{7, 0, 9, 9}));
    Native::ReadSubresourceVersionRun(v, 9, UINT32_MAX, UINT32_MAX, UINT32_MAX-1, out);
    assert((out == std::array<U64, 4>{9, 9, 9, 9}));
    std::cout << "20000 version rows match legacy per-layer reads, including zero/missing versions\n";
}

struct Pick {
    U32 key, source;
    U64 version;
    bool operator==(const Pick&) const = default;
};

void CheckPicks() {
    std::mt19937 rng(919);
    std::size_t checked = 0;
    for (unsigned trial = 0; trial < 512; ++trial) {
        Native::SubresourcePickIndex index;
        std::vector<Pick> legacy, fast;
        std::unordered_map<U32, U64> legacy_held, fast_held;
        for (unsigned n = 0; n < 1024; ++n) {
            const U32 key = ((rng() % 10 ? rng() % 16 : rng() % 24) << 16) |
                            (rng() % 10 ? rng() % 64 : rng() % 96);
            if (rng() % 5 == 0) {
                const auto h = rng() % 32;
                legacy_held[key] = fast_held[key] = h;
            }
            const U64 version = rng() % 32, own = rng() % 12, foreign = rng() % 12;
            const Pick p{key, n, version};
            const auto old_holds = std::max({legacy_held[key], own, foreign});
            const auto found = fast_held.find(key);
            const auto new_holds = std::max({found == fast_held.end() ? U64{0} : found->second,
                                             own, foreign});
            assert(old_holds == new_holds);
            if (!version || version <= old_holds) continue;
            auto old = std::find_if(legacy.begin(), legacy.end(),
                                    [&](const Pick& candidate) { return candidate.key == key; });
            if (old == legacy.end()) legacy.push_back(p);
            else if (version > old->version) *old = p;

            std::size_t at = Native::SubresourcePickIndex::Missing;
            if (Native::SubresourcePickIndex::Supports(key)) {
                at = index.Find(key);
            } else {
                auto match = std::find_if(fast.begin(), fast.end(),
                                          [&](const Pick& candidate) { return candidate.key == key; });
                if (match != fast.end()) at = std::size_t(match - fast.begin());
            }
            if (at == Native::SubresourcePickIndex::Missing) {
                index.Remember(key, fast.size());
                fast.push_back(p);
            } else if (version > fast[at].version) {
                fast[at] = p;
            }
            assert(fast == legacy); // order, exact source, first tie, and version
            ++checked;
        }
    }
    assert(checked > 100000);
    std::cout << checked << " candidate updates match legacy copy selection and tie ordering\n";
}

void CheckPartSync() {
    // Each frame updates six faces of an 18-face probe array, including a
    // read-only face and copied versions newer than its own drawing.
    std::array<U64, 18> whole{}, part{}, held{}, own_snapshot{}, part_snapshot{};
    std::size_t old_locks = 0, batched_locks = 0;
    for (U64 frame = 1; frame <= 120; ++frame) {
        for (U32 l = 0; l < 18; ++l) {
            if (l / 6 == frame % 3) whole[l] = frame * 2;
            if (l == (frame + 1) % 18) held[l] = frame * 2 + 1;
        }
        Native::ReadSubresourceVersionRun(whole, 0, 18, 0, 0, own_snapshot);
        Native::ReadSubresourceVersionRun(part, 0, 18, 0, 0, part_snapshot);
        batched_locks += 2;
        std::array<U64, 18> taken{}, reference{};
        for (U32 l = 0; l < 18; ++l) {
            const auto v = std::max(LegacyVersion(whole, 0, 18, 0, l), held[l]);
            const auto ref = LegacyVersion(part, 0, 18, 0, l);
            old_locks += 2;
            if (v > ref) reference[l] = v;
            const auto snapshot = std::max(own_snapshot[l], held[l]);
            if (snapshot > part_snapshot[l]) taken[l] = snapshot;
        }
        assert(taken == reference);
        for (U32 l = 0; l < 18; ++l) if (taken[l]) part[l] = taken[l];
    }
    assert(old_locks == 4320 && batched_locks == 240);
    std::cout << "120 modeled probe refreshes: identical layers, version reads use "
              << old_locks << " -> " << batched_locks << " lock acquisitions\n";
}
}
int main() {
    CheckRows();
    CheckPicks();
    CheckPartSync();
}
