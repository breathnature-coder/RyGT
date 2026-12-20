// SPDX-License-Identifier: GPL-2.0-or-later
// DIAG-GT7-933: check admission and query budget without Vulkan.
#include "video_core/renderer_vulkan/gt7_pass_profile_policy.h"
#include <cassert>
int main() {
    using namespace Vulkan::Gt7PassProfile;
    for (unsigned f = 0; f < 590; ++f)
        for (unsigned mask = 0; mask < 16; ++mask)
            for (unsigned pending = 0; pending <= Pools + 1; ++pending)
                for (unsigned lists = 0; lists <= ListsPerFrame + 1; ++lists)
                    assert(Sample(f, mask & 1, mask & 2, mask & 4, mask & 8, pending, lists) ==
                           (mask == 15 && f != 0 && f % 59 == 0 && pending < 16 && lists < 4));
    assert(TimestampMask(0) == 0 && TimestampMask(65) == 0);
    for (unsigned bits = 36; bits <= 64; ++bits) {
        const auto mask = TimestampMask(bits);
        assert(Elapsed(mask - 4, 5, mask) == 10);
        assert(Elapsed(5, 15, mask) == 10);
        assert(Elapsed(7, 7, mask) == 0);
    }
    for (unsigned cap = 2; cap <= 1024; ++cap)
        for (unsigned n = 0; n <= cap + 1; ++n)
            assert(Mark(n, cap) == (n + 1 < cap));
}
