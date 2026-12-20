// SPDX-License-Identifier: GPL-2.0-or-later
// PERF-GT7-932: exhaustively exercise the production admission and flags.
#include "common/gt7_input_mode.h"
#include "video_core/renderer_vulkan/shared_pipeline_policy.h"
#include <cassert>
#include <cstdint>
#ifdef RYTY_GPU
Common::GameTitle Common::CurrentGameTitle() {
    return LauncherGameTitle().value_or(GameTitle::GtSport);
}
#endif

int main(int argc, char** argv) {
    using namespace Vulkan;
    assert(argc == 2 && Common::Gt7TessFragmentRequested() == (argv[1][0] == '1'));
    for (unsigned mask = 0; mask < 2048; ++mask) {
        const auto bit = [mask](int n) { return bool(mask & (1u << n)); };
        const Gt7TessFragment test{bit(0), bit(1), bit(2), bit(3), bit(4), bit(5),
                                   bit(6), bit(7), bit(8), bit(9), bit(10)};
        const bool split = test.Split();
        assert(split == (mask == 511));
        for (int part = 0; part < 4; ++part) {
            constexpr unsigned original = 0x881u, disable = 1u;
            const auto flags = Gt7TessFragment::LibraryFlags(original, disable, split, part == 2);
            assert(flags == (mask == 511 && part == 2 ? 0x880u : original));
        }
    }
    for (int mode = 0; mode < 2; ++mode) {
        auto p = SharedPipelinePolicy::Select(true, false, true, mode != 0);
        assert(p.libraries && !p.background_optimization && p.disable_optimization);
        assert(!Mr14SharedTessellationEnabled(true));
    }
}
