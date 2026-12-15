// SPDX-License-Identifier: GPL-2.0-or-later
#include "ryty_gpu/native/region_refresh_copy_batch.h"
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <random>
#include <vector>

struct Copy {
    std::uint64_t srcOffset{}, dstOffset{}, size{};
    friend bool operator==(const Copy&, const Copy&) = default;
};
struct Span { unsigned source; Copy copy; };
struct Page { std::vector<Span> base, overlay; };
constexpr std::uint64_t P = 4096;

static std::uint8_t Byte(unsigned source, std::uint64_t offset) {
    const auto x = (offset * 0x9e3779b97f4a7c15ull) ^ (std::uint64_t{source} * 0xbf58476d1ce4e5b9ull);
    return static_cast<std::uint8_t>(x ^ (x >> 19) ^ (x >> 37));
}

struct Result { std::size_t old_calls{}, calls{}, overlay_pages{}, barriers{}; };

static Result Verify(const std::vector<Page>& pages) {
    const auto size = pages.size() * P;
    std::vector<std::uint8_t> expected(size, 0xa7), actual = expected;
    std::vector<bool> phase_written(size);
    Result result;
    auto write = [&](auto& dst, unsigned source, Copy c, bool check_phase) {
        assert(c.size && c.srcOffset % 4 == 0 && c.dstOffset % 4 == 0 && c.size % 4 == 0);
        assert(c.dstOffset <= size && c.size <= size - c.dstOffset);
        for (std::uint64_t k = 0; k < c.size; ++k) {
            const auto at = c.dstOffset + k;
            if (check_phase) {
                assert(!phase_written[at]);
                phase_written[at] = true;
            }
            dst[at] = Byte(source, c.srcOffset + k);
        }
    };
    // Independent oracle: old interleaved page-by-page schedule. Overlays
    // overwrite same-page base bytes, never any other page's bytes.
    for (const auto& page : pages) {
        for (auto item : page.base) { write(expected, item.source, item.copy, false); ++result.old_calls; }
        if (!page.overlay.empty()) ++result.overlay_pages;
        for (auto item : page.overlay) { write(expected, item.source, item.copy, false); ++result.old_calls; }
    }

    Native::RegionRefreshCopyBatch<unsigned, Copy> batch;
    const auto emit = [&](unsigned source, std::span<const Copy> copies) {
        assert(!copies.empty() && copies.size() <= 64);
        ++result.calls;
        for (const auto c : copies) write(actual, source, c, true);
    };
    const auto barrier = [&] {
        ++result.barriers;
        std::fill(phase_written.begin(), phase_written.end(), false);
    };
    for (const auto& page : pages)
        for (auto item : page.base) batch.Add(item.source, item.copy, emit);
    batch.FinishBase(result.overlay_pages != 0, emit, barrier);
    for (const auto& page : pages)
        for (auto item : page.overlay) batch.Add(item.source, item.copy, emit);
    batch.Flush(emit);
    assert(actual == expected);
    assert(result.barriers == (result.overlay_pages == 0 ? 0u : 1u));
    assert(result.calls <= result.old_calls);
    return result;
}

static void CheckCapacityAndBoundaries() {
    Native::RegionRefreshCopyBatch<unsigned, Copy, 3> batch;
    std::vector<std::pair<unsigned, std::vector<Copy>>> output;
    const auto emit = [&](unsigned source, std::span<const Copy> copies) {
        output.emplace_back(source, std::vector<Copy>(copies.begin(), copies.end()));
    };
    batch.Add(1, {0, 0, 4}, emit);
    batch.Add(1, {4, 4, 4}, emit); // adjacent, merge
    batch.Add(1, {80, 12, 4}, emit);
    batch.Add(1, {88, 20, 4}, emit);
    batch.Add(1, {100, 28, 4}, emit); // capacity flush
    batch.Add(2, {0, 32, 4}, emit); // source switch
    batch.Add(2, {4, 0, 4}, emit); // unordered: preserve order, no accidental merge
    batch.Add(2, {8, 4, 0}, emit); // no empty copy
    batch.Flush(emit);
    batch.Flush(emit); // no empty command
    assert(output.size() == 4);
    assert(output[0].first == 1 && output[0].second.size() == 3);
    assert((output[0].second[0] == Copy{0, 0, 8}));
    assert((output[1].second[0] == Copy{100, 28, 4}));
    assert(output[2].first == 2 && output[3].first == 2);
    assert(output[3].second[0].dstOffset == 0);
}

int main() {
    CheckCapacityAndBoundaries();
    assert(Verify({}).calls == 0);
    std::vector<Page> continuous(256);
    for (std::size_t i = 0; i < continuous.size(); ++i) {
        continuous[i].base.push_back({1, {i * P, i * P, P}});
        continuous[i].overlay.push_back({2, {i * P, i * P, P}});
    }
    const auto dense = Verify(continuous);
    assert(dense.old_calls == 512 && dense.calls == 2 && dense.overlay_pages == 256 && dense.barriers == 1);
    std::vector<Page> sparse(256);
    for (std::size_t i = 0; i < sparse.size(); ++i) {
        sparse[i].base.push_back({1, {i * P, i * P, P}});
        sparse[i].overlay.push_back({2, {i * P + 64, i * P + 64, 16}});
    }
    const auto scattered = Verify(sparse);
    assert(scattered.old_calls == 512 && scattered.calls == 5 && scattered.barriers == 1);
    // Overlay-only, base-only, remapped whole pages, split imported views,
    // partial snapshots and dirty page holes, including short final pages.
    std::mt19937 random(909);
    for (unsigned trial = 0; trial < 1024; ++trial) {
        std::vector<Page> pages(1 + random() % 16);
        for (std::size_t i = 0; i < pages.size(); ++i) {
            const auto addr = i * P;
            const auto limit = i + 1 == pages.size() ? 4 * (1 + random() % (P / 4)) : P;
            const auto make = [&](std::vector<Span>& spans, unsigned src_base) {
                for (std::uint64_t off = 0; off < limit;) {
                    auto n = std::min<std::uint64_t>(4 * (1 + random() % 128), limit - off);
                    if (random() % 3 != 0) {
                        const auto src = src_base + random() % 3;
                        const auto src_offset = 4 * (random() % 64) + addr + off;
                        spans.push_back({static_cast<unsigned>(src), {src_offset, addr + off, n}});
                    }
                    off += n;
                }
            };
            if (random() % 4) make(pages[i].base, 1);
            if (random() % 3) make(pages[i].overlay, 4);
        }
        Verify(pages);
    }
    std::cout << "region refresh: 1024 randomized byte-exact schedules; "
              << "256-page dense copies " << dense.old_calls << " -> " << dense.calls
              << "; sparse " << scattered.old_calls << " -> " << scattered.calls
              << "; overlay barriers " << dense.overlay_pages << " -> " << dense.barriers << '\n';
}
