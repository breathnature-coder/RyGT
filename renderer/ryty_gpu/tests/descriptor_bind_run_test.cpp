// SPDX-License-Identifier: GPL-2.0-or-later
#include "ryty_gpu/native/descriptor_bind_run.h"
#include "src/video_core/renderer_vulkan/binding_command_memo.h"

#include <array>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <span>
#include <vector>

using Offset = std::uint32_t;
using Set = std::uint64_t;
struct Event {
    unsigned index{};
    Set set{};
    std::vector<Offset> offsets;
    bool push{};
    bool operator==(const Event&) const = default;
};

int main() {
    // All five stage set positions: absent, memo hit, static bind, dynamic
    // bind, or push. Flatten emitted batches and compare with old per-set binds.
    constexpr unsigned slots = 5;
    unsigned cases = 0, old_calls = 0, new_calls = 0;
    for (unsigned pattern = 0; pattern < 3125; ++pattern) {
        unsigned code = pattern;
        std::array<std::vector<Offset>, slots> offsets;
        std::vector<Event> expected, actual;
        Native::DescriptorBindRun<Set, slots, 8> run; // force offsets-capacity splits too
        unsigned previous_calls = 0, calls = 0;
        int last_static = -2;
        const auto emit = [&](unsigned first, std::span<const Set> sets,
                              std::span<const Offset> dynamic) {
            ++calls;
            assert(!sets.empty() && first + sets.size() <= slots);
            std::size_t at = 0;
            for (unsigned i = 0; i < sets.size(); ++i) {
                const auto& want = offsets[first + i];
                assert(at + want.size() <= dynamic.size());
                const auto slice = dynamic.subspan(at, want.size());
                actual.push_back({first + i, sets[i], {slice.begin(), slice.end()}, false});
                at += want.size();
            }
            assert(at == dynamic.size());
        };
        for (unsigned i = 0; i < slots; ++i) {
            const auto type = code % 5;
            code /= 5;
            const Set set = 101 + i;
            if (type <= 1) continue; // no bind or memo hit: do not bridge the gap
            if (type == 4) {
                run.Flush(emit);
                actual.push_back({i, 0, {}, true});
                expected.push_back({i, 0, {}, true});
                ++previous_calls;
                last_static = -2;
                continue;
            }
            if (type == 3) {
                for (unsigned n = 0; n < 1 + (pattern + i) % 12; ++n)
                    offsets[i].push_back(1000 * i + n);
                ++previous_calls;
                last_static = -2;
            } else {
                if (last_static + 1 != static_cast<int>(i)) ++previous_calls;
                last_static = static_cast<int>(i);
            }
            expected.push_back({i, set, offsets[i], false});
            run.Append(i, set, offsets[i], emit);
        }
        run.Flush(emit);
        run.Flush(emit); // empty flush emits nothing
        assert(actual == expected);
        // Push calls appear in both sequences; native bind count cannot increase over
        // static-only runs + separate dynamic calls (cap splits are at dynamic additions).
        unsigned pushes = 0;
        for (const auto& e : actual) pushes += e.push;
        assert(calls + pushes <= previous_calls);
        old_calls += previous_calls;
        new_calls += calls + pushes;
        ++cases;
    }
    assert(new_calls < old_calls);

    // One dynamic span stays borrowed even between static neighbors, and an
    // oversized span is legal in a single run rather than dropped/truncated.
    std::array<Offset, 12> large{};
    Native::DescriptorBindRun<Set, slots, 8> borrowed;
    unsigned borrowed_calls = 0;
    const auto one = [&](unsigned first, std::span<const Set> sets, std::span<const Offset> values) {
        ++borrowed_calls;
        assert(first == 0 && sets.size() == 3);
        assert(values.data() == large.data() && values.size() == large.size());
    };
    borrowed.Append(0, 100, {}, one);
    borrowed.Append(1, 101, large, one);
    borrowed.Append(2, 102, {}, one);
    borrowed.Flush(one);
    assert(borrowed_calls == 1);

    // Zero scratch is used by the static-only compatibility path.
    Native::DescriptorBindRun<Set, slots, 0> static_run;
    unsigned static_calls = 0;
    const auto static_emit = [&](unsigned first, std::span<const Set> sets,
                                 std::span<const Offset> values) {
        ++static_calls;
        assert(first == 2 && sets.size() == 2 && values.empty());
    };
    static_run.Append(2, 10, {}, static_emit);
    static_run.Append(3, 11, {}, static_emit);
    static_run.Flush(static_emit);
    assert(static_calls == 1);

    // Test serial memo integration: record memo only after emit, with exact
    // per-set offsets, not the entire merged span for each set.
    Vulkan::BindingCommandMemo<unsigned, Set, unsigned, slots> memo;
    memo.Prepare(5, 0, 7);
    std::array<std::vector<Offset>, slots> values{{{}, {12, 24}, {36}, {}, {48}}};
    Native::DescriptorBindRun<Set, slots> run;
    unsigned emitted = 0;
    const auto emit = [&](unsigned first, std::span<const Set> sets,
                          std::span<const Offset> merged) {
        ++emitted;
        unsigned n = 0;
        for (unsigned i = 0; i < sets.size(); ++i) {
            unsigned index = first + i;
            assert(!memo.SameSet(index, sets[i]));
            const auto& v = values[index];
            if (v.empty()) memo.NoteSet(index, sets[i]);
            else memo.NoteDynamicSet(index, sets[i], v);
            n += v.size();
        }
        assert(n == merged.size());
    };
    const auto bind_draw = [&] {
        for (unsigned i = 0; i < slots; ++i) {
            const Set s = 50 + i;
            if (values[i].empty() ? memo.SameSet(i, s) : memo.SameDynamicSet(i, s, values[i]))
                continue;
            run.Append(i, s, values[i], emit);
        }
        run.Flush(emit);
    };
    bind_draw();
    assert(emitted == 1);
    bind_draw();
    assert(emitted == 1);
    values[1][1] = 25; values[4][0] = 49;
    bind_draw();
    assert(emitted == 3); // gap between two changed dynamic sets
    bind_draw();
    assert(emitted == 3);
    memo.Invalidate();
    bind_draw();
    assert(emitted == 4);

    std::cout << "descriptor bind runs: " << cases << " plans; old calls " << old_calls
              << ", new calls " << new_calls << "; exact state and offsets passed\n";
}
