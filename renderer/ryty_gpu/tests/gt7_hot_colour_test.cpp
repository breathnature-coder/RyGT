// SPDX-License-Identifier: GPL-2.0-or-later
// PERF-GT7-935: exact admission for the measured pairs and all negative gates.
#include "common/gt7_input_mode.h"
#include "video_core/renderer_vulkan/gt7_hot_colour_policy.h"
#include <cassert>
#ifdef RYTY_GPU
Common::GameTitle Common::CurrentGameTitle() {
    return LauncherGameTitle().value_or(GameTitle::GtSport);
}
#endif
int main(int argc, char** argv) {
    using namespace Vulkan;
    assert(argc == 2 && Common::Gt7HotColourRequested() == (argv[1][0] == '1'));
    for (const auto& pair : Gt7HotColourPairs) {
        assert(Gt7HotColourPairMatches(pair.vertex, pair.fragment));
        assert(!Gt7HotColourPairMatches(pair.vertex | (1ull << 48), pair.fragment));
        assert(!Gt7HotColourPairMatches(pair.vertex, pair.fragment | (1ull << 48)));
        assert(!Gt7HotColourPairMatches(pair.fragment, pair.vertex));
        for (const auto& other : Gt7HotColourPairs)
            assert(Gt7HotColourPairMatches(pair.vertex, other.fragment) ==
                   (pair.vertex == other.vertex));
        for (unsigned m = 0; m < (1u << 14); ++m) {
            const auto b = [m](unsigned n) { return bool(m & (1u << n)); };
            const Gt7HotColourAdmission a{b(0),b(1),b(2),b(3),b(4),b(5),b(6),b(7),
                b(8),b(9),b(10),b(11),b(12),b(13),pair.vertex,pair.fragment};
            assert(a.Whole() == (m == 63));
            auto wrong = a;
            wrong.ps = 0;
            assert(!wrong.Whole());
        }
    }
    assert(!Gt7HotColourPairMatches(0, 0));
}
