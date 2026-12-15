// SPDX-License-Identifier: GPL-2.0-or-later
#include "ryty_gpu/native/native_sync_batch.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <random>
#include <span>
#include <utility>
#include <vector>

namespace {
struct Layers {
    std::uint32_t mipLevel{}, baseArrayLayer{}, layerCount{};
    bool operator==(const Layers&) const = default;
};
struct Copy {
    Layers srcSubresource, dstSubresource;
    std::uint32_t extent{}, srcOffset{}, dstOffset{};
    bool operator==(const Copy&) const = default;
};
using Transfer = std::pair<int, Copy>;

void CheckBarriers() {
    Native::FullBarrierReceipt receipt;
    int ring{}, other_ring{}, list{}, other_list{};
    assert(!receipt.Matches(&ring, &list, 1, 0));
    receipt.Remember(&ring, &list, 1, 128);
    assert(receipt.Matches(&ring, &list, 1, 128));
    assert(!receipt.Matches(&other_ring, &list, 1, 128));
    assert(!receipt.Matches(&ring, &other_list, 1, 128));
    assert(!receipt.Matches(&ring, &list, 2, 128));
    assert(!receipt.Matches(&ring, &list, 1, 129));
    assert(!receipt.Matches(nullptr, &list, 1, 128));
    receipt.Invalidate();
    assert(!receipt.Matches(&ring, &list, 1, 128));

    // Two requests separated only by CPU bookkeeping can reuse the barrier;
    // every intervening ring operation, new list or ineligible mode loses proof.
    std::mt19937 rng(913);
    std::uint64_t serial = 1, pos = 0;
    bool reference_adjacent = false;
    std::size_t requests = 0, emitted = 0, reused = 0, bookkeeping = 0;
    for (std::size_t i = 0; i < 100000; ++i) {
        const auto event = rng() % 10;
        if (event < 6) {
            const bool eligible = event != 0;
            const bool reuse = eligible && receipt.Matches(&ring, &list, serial, pos);
            assert(reuse == (eligible && reference_adjacent));
            ++requests;
            // Every request retains logical CPU work, even if GPU barrier reused.
            ++bookkeeping;
            if (reuse) ++reused;
            else {
                ++emitted;
                pos += 64;
                if (eligible) receipt.Remember(&ring, &list, serial, pos);
                else receipt.Invalidate();
            }
            reference_adjacent = eligible;
        } else if (event <= 7) {
            pos += 16 + 8 * (rng() % 20); // dispatch, copy, timestamp, control
            reference_adjacent = false;
        } else if (event == 8) {
            ++serial; // command list reused, same address
            reference_adjacent = false;
        } // event 9: CPU-only work, no ring emission
    }
    assert(reused && requests == emitted + reused && bookkeeping == requests);
    receipt.Invalidate();
    std::uint64_t end = 0;
    std::size_t calls = 0;
    for (int n = 0; n < 64; ++n) {
        if (!receipt.Matches(&ring, &list, 42, end)) {
            ++calls; end += 64;
            receipt.Remember(&ring, &list, 42, end);
        }
    }
    assert(calls == 1);
    std::cout << "adjacent barrier requests 64 -> " << calls
              << " commands; 100000 randomized recording events passed\n";
}

void CheckFeedbackBarrierFusion() {
    // Every input bit participates in admission; the chain/non-distinct
    // condition and existing adjacent receipt must independently block fusion.
    for (unsigned flags = 0; flags < 128; ++flags) {
        const Native::FeedbackEntryBarrierProof proof{
            bool(flags & 1), bool(flags & 2), bool(flags & 4),
            bool(flags & 8), bool(flags & 16)};
        const bool plain = flags & 32, covered = flags & 64;
        const bool expected = flags == (1 | 2 | 32);
        assert(Native::CombineFeedbackEntryBarrier(proof, plain, covered) == expected);
    }
    struct ImageBarrier {
        int image;
        const void* pNext = nullptr;
        unsigned srcAccess = 3, dstAccess = 3, srcStages = 255, dstStages = 255;
        unsigned oldLayout = 1, newLayout = 2;
        bool operator==(const ImageBarrier&) const = default;
    };
    int chain{};
    const std::array<ImageBarrier, 3> distinct{{{1}, {2}, {3}}};
    const std::array<ImageBarrier, 2> duplicate{{{1}, {1}}};
    const std::array<ImageBarrier, 2> chained{{{1}, {2, &chain}}};
    const std::array<ImageBarrier, 1> invalid{{{0}}};
    auto plain = [](const auto& images) {
        return Native::PlainDistinctFeedbackImages(std::span<const ImageBarrier>{images});
    };
    assert(plain(distinct) && !plain(duplicate) && !plain(chained) && !plain(invalid));
    assert(!Native::PlainDistinctFeedbackImages(std::span<const ImageBarrier>{}));

    // Model the actual admission and emission path, including a previously
    // emitted full receipt and a fallback requiring work between dependencies.
    // The union of access scopes and exact layout barriers is unchanged;
    // only the number of recorder calls changes. Never reuse a receipt after
    // the final (possibly combined) layout transition.
    struct Command {
        bool full{};
        std::vector<ImageBarrier> images;
    };
    Native::FullBarrierReceipt receipt;
    Native::FeedbackEntryBarrierProof proof{true, true, false, false, false};
    int ring{}, list{};
    std::uint64_t position = 0;
    auto record = [&](bool covered, bool between, const auto& images) {
        std::vector<Command> commands;
        if (covered) receipt.Remember(&ring, &list, 7, position);
        else receipt.Invalidate();
        proof.pending_writebacks = between;
        const bool reused = !between && receipt.Matches(&ring, &list, 7, position);
        const bool combined = Native::CombineFeedbackEntryBarrier(proof, plain(images), reused);
        unsigned logical_full = reused ? 1 : 0;
        const auto emit = [&](bool full, bool layout) {
            if (full) ++logical_full;
            auto& command = commands.emplace_back();
            command.full = full;
            if (layout) command.images.assign(images.begin(), images.end());
            ++position;
            if (full && !layout) receipt.Remember(&ring, &list, 7, position);
            else receipt.Invalidate();
        };
        if (!reused) emit(true, combined);
        if (between) ++position; // independent recorded writeback
        if (!combined) emit(false, true);
        assert(logical_full == 1);
        assert(!receipt.Matches(&ring, &list, 7, position));
        assert(commands.back().images == std::vector<ImageBarrier>(images.begin(), images.end()));
        return commands.size();
    };
    assert(record(false, false, distinct) == 1); // full + 3 image barriers
    assert(record(true, false, distinct) == 1);  // just image barriers (full was covered)
    assert(record(false, true, distinct) == 2);  // keep writeback between calls
    assert(record(false, false, duplicate) == 2);
    assert(record(false, false, chained) == 2);
    for (unsigned n = 0; n < 1000; ++n)
        assert(record(false, false, distinct) == 1);
    std::cout << "PERF-SGT-920: 128 admission combinations; 1000 eligible feedback entries "
                 "2000 -> 1000 barrier calls; exact image dependencies and receipt invalidation passed\n";
}

std::size_t CheckCopies(std::span<const Transfer> expected) {
    constexpr int dst = 9;
    Native::ImageSubresourceCopyBatch<int, Copy> batch(dst);
    std::vector<Transfer> actual;
    std::size_t calls = 0;
    auto emit = [&](int src, std::span<const Copy> copies) {
        ++calls;
        assert(!copies.empty() && copies.size() <= 16);
        if (src == dst) assert(copies.size() == 1);
        // Independent subresource oracle: same mip and intersecting layer
        // intervals are never packed together, on either side.
        auto disjoint = [](const Layers& a, const Layers& b) {
            if (a.mipLevel != b.mipLevel) return true;
            for (std::uint64_t layer = a.baseArrayLayer;
                 layer < std::uint64_t(a.baseArrayLayer) + a.layerCount; ++layer) {
                if (layer >= b.baseArrayLayer &&
                    layer < std::uint64_t(b.baseArrayLayer) + b.layerCount) return false;
            }
            return true;
        };
        for (std::size_t i = 0; i < copies.size(); ++i) {
            for (std::size_t j = 0; j < i; ++j) {
                assert(disjoint(copies[i].srcSubresource, copies[j].srcSubresource));
                assert(disjoint(copies[i].dstSubresource, copies[j].dstSubresource));
            }
            actual.emplace_back(src, copies[i]);
        }
    };
    for (const auto& [src, copy] : expected) batch.Add(src, copy, emit);
    batch.Flush(emit);
    batch.Flush(emit); // no duplicate work
    assert(actual.size() == expected.size());
    assert(std::equal(actual.begin(), actual.end(), expected.begin()));
    return calls;
}
void CheckImages() {
    std::vector<Transfer> transfers;
    for (std::uint32_t n = 0; n < 64; ++n)
        transfers.emplace_back(1, Copy{{n / 8, n % 8, 1}, {n / 8, n % 8, 1}, 64 - n});
    assert(CheckCopies(transfers) == 4);
    std::cout << "64 disjoint image regions -> 4 calls\n";
    transfers = {{1, {{0, 0, 2}, {0, 0, 2}, 16}},
                 {1, {{0, 2, 2}, {0, 1, 2}, 16}}, // destination overlap
                 {1, {{0, 3, 2}, {0, 4, 2}, 16}}, // source overlap
                 {9, {{0, 0, 1}, {0, 1, 1}, 16}}, // self copy
                 {2, {{1, 0, 1}, {1, 1, 1}, 16}}, // source change
                 {2, {{2, 0, 1}, {2, 1, 1}, 16}}};
    assert(CheckCopies(transfers) == 5);
    assert(!Native::CopyLayersDisjoint(Layers{0, UINT32_MAX-1, 3}, Layers{0, UINT32_MAX, 1}));
    assert(!Native::CopyLayersDisjoint(Layers{0, 0, 0}, Layers{1, 0, 1}));
    std::mt19937 rng(913);
    for (unsigned run = 0; run < 2048; ++run) {
        transfers.clear();
        for (unsigned i = 0; i < 128; ++i) {
            const auto layer = [&] {
                return Layers{std::uint32_t(rng()%8), std::uint32_t(rng()%64),
                              std::uint32_t(rng()%4+1)};
            };
            const int src = rng()%10;
            transfers.emplace_back(src, Copy{layer(), layer(), std::uint32_t(rng()%128+1)});
        }
        CheckCopies(transfers);
    }
    std::cout << "2048 randomized image-copy streams: exact regions/order, overlap and alias fallback passed\n";
}
// PERF-SGT-918: emulate copy contents independently of the batch planner.
// Every requested copy is executed by the oracle, while optimized copies
// execute only when emitted. Distinct source images are immutable; self copies
// read back from the destination, making unsafe reorder/elision observable.
void CheckDedup() {
    constexpr int dst = 3;
    using Texels = std::array<std::array<std::array<std::uint32_t, 8>, 4>, 8>;
    const auto run = [&](const std::vector<Transfer>& transfers, bool dedup) {
        std::array<Texels, 4> baseline{};
        for (unsigned i = 0; i < baseline.size(); ++i)
            for (unsigned m = 0; m < 8; ++m)
                for (unsigned l = 0; l < 4; ++l)
                    for (unsigned x = 0; x < 8; ++x)
                        baseline[i][m][l][x] = (i * 8 + m) * 32 + l * 8 + x;
        auto actual = baseline;
        auto copy = [&](auto& images, int src, const Copy& c) {
            const auto before = images[src];
            for (unsigned l = 0; l < c.dstSubresource.layerCount; ++l)
                for (unsigned x = 0; x < c.extent; ++x)
                    images[dst][c.dstSubresource.mipLevel][c.dstSubresource.baseArrayLayer + l]
                        [c.dstOffset + x] = before[c.srcSubresource.mipLevel]
                        [c.srcSubresource.baseArrayLayer + l][c.srcOffset + x];
        };
        Native::ImageSubresourceCopyBatch<int, Copy> batch(dst, dedup);
        std::size_t omitted = 0, emitted = 0;
        auto emit = [&](int src, std::span<const Copy> copies) {
            for (const auto& c : copies) {
                copy(actual, src, c);
                ++emitted;
            }
        };
        for (const auto& [src, c] : transfers) {
            copy(baseline, src, c);
            if (!batch.Add(src, c, emit)) ++omitted;
        }
        batch.Flush(emit);
        assert(emitted + omitted == transfers.size());
        assert(actual == baseline);
        return omitted;
    };

    // Model FIX-207: for every selected mip, repeat the remaining mip tail.
    std::vector<Transfer> tail;
    for (unsigned first = 0; first < 8; ++first)
        for (unsigned m = first; m < 8; ++m)
            tail.emplace_back(1, Copy{{m, 0, 4}, {m, 0, 4}, 8});
    assert(run(tail, false) == 0);
    assert(run(tail, true) == 28); // 36 -> 8, not an FPS or workload estimate

    const Copy a{{0, 0, 1}, {0, 0, 1}, 4};
    auto b = a;
    b.dstOffset = 1;
    auto c = a;
    c.srcOffset = 1;
    auto d = a;
    d.extent = 5;
    // A conflicting region, another source, or a self copy forces a flush,
    // even if an identical region was requested earlier.
    assert(run({{1, a}, {1, b}, {1, a}}, true) == 0);
    assert(run({{1, a}, {1, c}, {1, a}}, true) == 0);
    assert(run({{1, a}, {1, d}, {1, a}}, true) == 0);
    assert(run({{1, a}, {2, a}, {1, a}}, true) == 0);
    assert(run({{1, a}, {dst, b}, {1, a}}, true) == 0);
    assert(run({{dst, b}, {dst, b}}, true) == 0);

    // Full batches may still eliminate an exact repeat, but cannot overrun.
    std::vector<Transfer> full;
    for (unsigned m = 0; m < 8; ++m)
        for (unsigned l = 0; l < 2; ++l)
            full.emplace_back(1, Copy{{m, l, 1}, {m, l, 1}, 8});
    full.push_back(full.front());
    full.emplace_back(1, Copy{{0, 2, 1}, {0, 2, 1}, 8});
    full.push_back(full.front());
    assert(run(full, true) == 1);

    std::mt19937 rng(918);
    std::size_t omitted = 0;
    for (unsigned trial = 0; trial < 1024; ++trial) {
        std::vector<Transfer> copies;
        for (unsigned i = 0; i < 128; ++i) {
            if (!copies.empty() && rng() % 3 == 0) {
                const auto repeat = copies[rng() % copies.size()];
                copies.push_back(repeat);
                continue;
            }
            const std::uint32_t n = rng() % 4 + 1, len = rng() % 8 + 1;
            auto layers = [&] {
                return Layers{std::uint32_t(rng() % 8), std::uint32_t(rng() % (5 - n)), n};
            };
            copies.emplace_back(rng() % 4, Copy{
                layers(), layers(), len, std::uint32_t(rng() % (9 - len)),
                std::uint32_t(rng() % (9 - len))});
        }
        omitted += run(copies, true);
    }
    assert(omitted > 0);
    std::cout << "PERF-SGT-918: 36 repeated mip regions -> 8, 1024 randomized byte-content "
                 "streams passed; " << omitted << " exact duplicate regions omitted\n";
}
}
int main() {
    CheckBarriers();
    CheckFeedbackBarrierFusion();
    CheckImages();
    CheckDedup();
}
