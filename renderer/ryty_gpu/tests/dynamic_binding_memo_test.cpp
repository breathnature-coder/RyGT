// SPDX-License-Identifier: GPL-2.0-or-later
// PERF-SGT-904: exact dynamic descriptor binding reuse and conservative fallback.
#include "video_core/renderer_vulkan/binding_command_memo.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <random>
#include <vector>

using Memo = Vulkan::BindingCommandMemo<std::uint64_t, std::uint64_t,
                                        std::array<unsigned, 4>, 5>;
using Offsets = std::vector<std::uint32_t>;

int main() {
    Memo memo;
    memo.Prepare(5, 0, 3, 1);
    const Offsets offsets{0, 256, 512, 1024};
    unsigned calls = 0;
    for (unsigned i = 0; i < 10000; ++i) {
        if (!memo.SameDynamicSet(1, 17, offsets)) {
            ++calls;
            memo.NoteDynamicSet(1, 17, offsets);
        }
    }
    assert(calls == 1);
    assert(!memo.SameSet(1, 17));
    assert(!memo.SameDynamicSet(0, 17, offsets));
    assert(!memo.SameDynamicSet(1, 18, offsets));
    auto modified = offsets;
    modified[2] += 256;
    assert(!memo.SameDynamicSet(1, 17, modified));
    modified.pop_back();
    assert(!memo.SameDynamicSet(1, 17, modified));
    memo.NoteDynamicSet(1, 17, modified);
    const auto copy = modified;
    modified[0] = 77;
    assert(memo.SameDynamicSet(1, 17, copy));
    assert(!memo.SameDynamicSet(1, 17, modified));
    // Newly allocated or rewritten sets with recycled handles must rebind.
    memo.ForgetSet(1);
    assert(!memo.SameDynamicSet(1, 17, copy));
    memo.NoteDynamicSet(1, 17, copy);
    memo.NoteSet(1, 17);
    assert(memo.SameSet(1, 17) && !memo.SameDynamicSet(1, 17, copy));
    const std::array<std::uint64_t, 3> pushed{1, 2, 3};
    memo.NoteDynamicSet(1, 17, copy);
    memo.NotePushed(1, pushed);
    assert(memo.SamePushed(1, pushed) && !memo.SameDynamicSet(1, 17, copy));
    memo.NoteDynamicSet(1, 17, copy);
    assert(!memo.SamePushed(1, pushed));
    const Offsets at_limit(Memo::MaxMemoizedDynamicOffsets, 256);
    const Offsets over_limit(Memo::MaxMemoizedDynamicOffsets + 1, 256);
    memo.NoteDynamicSet(1, 17, at_limit);
    assert(memo.SameDynamicSet(1, 17, at_limit));
    memo.NoteDynamicSet(1, 17, over_limit);
    assert(!memo.SameDynamicSet(1, 17, over_limit));
    memo.NoteDynamicSet(1, 17, {});
    assert(!memo.SameSet(1, 17) && !memo.SameDynamicSet(1, 17, {}));

    // Independently modeled command state. A changed layout, bind point, list
    // epoch or foreign-command epoch invalidates all known binding state.
    struct State {
        unsigned kind = 0; // unknown, static, dynamic, push
        std::uint64_t set = 0;
        Offsets offsets;
        std::array<std::uint64_t, 3> pushed{};
    };
    std::array<State, 5> actual;
    std::mt19937_64 rng(904);
    std::uint64_t layout = 5, epoch = 3, commands = 1;
    unsigned point = 0, hits = 0;
    memo.Invalidate();
    for (unsigned i = 0; i < 300000; ++i) {
        bool invalid = false;
        if (rng() % 43 == 0) { ++layout; invalid = true; }
        if (rng() % 47 == 0) { point ^= 1; invalid = true; }
        if (rng() % 53 == 0) { ++epoch; invalid = true; }
        if (rng() % 59 == 0) { ++commands; invalid = true; }
        if (rng() % 61 == 0) { memo.Invalidate(); invalid = true; }
        if (invalid) actual = {};
        memo.Prepare(layout, point, epoch, commands);
        const auto index = std::size_t(rng() % actual.size());
        auto& current = actual[index];
        const unsigned kind = 1 + unsigned(rng() % 3);
        std::uint64_t set = 1 + rng() % 13;
        if (kind == 2) {
            Offsets want(1 + rng() % 40);
            for (auto& offset : want) offset = 256 * std::uint32_t(rng() % 16);
            if (current.kind == 2 && rng() % 2 == 0) {
                set = current.set; want = current.offsets;
            }
            const bool fresh = rng() % 11 == 0;
            if (fresh) memo.ForgetSet(index);
            const bool expected = !fresh && current.kind == 2 && current.set == set &&
                                  current.offsets == want &&
                                  want.size() <= Memo::MaxMemoizedDynamicOffsets;
            const bool same = memo.SameDynamicSet(index, set, want);
            assert(same == expected);
            if (!same) {
                current = {2, set, want, {}};
                memo.NoteDynamicSet(index, set, want);
            } else ++hits;
            assert(current.kind == 2 && current.set == set && current.offsets == want);
            assert(!memo.SameSet(index, set));
        } else if (kind == 1) {
            const bool same = memo.SameSet(index, set);
            assert(same == (current.kind == 1 && current.set == set));
            if (!same) {
                current = {1, set, {}, {}};
                memo.NoteSet(index, set);
            }
        } else {
            const std::array<std::uint64_t, 3> words{rng() % 3, rng() % 7, rng() % 11};
            const bool same = memo.SamePushed(index, words);
            assert(same == (current.kind == 3 && current.pushed == words));
            if (!same) {
                current = {3, 0, {}, words};
                memo.NotePushed(index, words);
            }
        }
        if (rng() % 23 == 0) {
            memo.ForgetSet(index);
            current = {};
        }
    }
    assert(hits > 1000);
    std::cout << "PASS: 300000 mixed state transitions; repeated dynamic binds 10000 -> "
              << calls << "; randomized safe reuse hits=" << hits << "\n";
}
