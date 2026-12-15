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
    std::uint32_t extent{};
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
}
int main() {
    CheckBarriers();
    CheckImages();
}
