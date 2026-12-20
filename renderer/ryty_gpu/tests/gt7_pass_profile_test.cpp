// SPDX-License-Identifier: GPL-2.0-or-later
// DIAG-GT7-934: frame admission, contiguous query reservations, saturation and retirement.
#include "video_core/renderer_vulkan/gt7_pass_profile_policy.h"
#include <cassert>
#include <vector>
int main() {
    using namespace Vulkan::Gt7PassProfile;
    for (unsigned f = 0; f < 890; ++f)
        for (unsigned mask = 0; mask < 16; ++mask)
            assert(Sample(f, mask & 1, mask & 2, mask & 4, mask & 8) ==
                   (mask == 15 && f != 0 && f % Interval == 0));
    for (unsigned n = 0; n < 32; n += 4) {
        assert(Detailed(n * Interval) == Detailed((n+1) * Interval));
        assert(Detailed((n+2) * Interval) == Detailed((n+3) * Interval));
        assert(Detailed(n * Interval) != Detailed((n+2) * Interval));
    }
    // Simulated frame with 700 lists, graphics beginning after the first 40.
    // Every written query index is unique, no gaps, no overruns, including truncated tails.
    for (bool detailed : {false, true}) {
        for (unsigned mode = 0; mode < 4; ++mode) {
            unsigned used = 0, lists = 0;
            std::vector<bool> written(Queries);
            for (unsigned i = 0; i < 3000; ++i) {
                const unsigned cap = Capacity(used, lists, detailed);
                if (!cap) {
                    assert(lists == ListsPerFrame || Queries - used < 2);
                    continue;
                }
                assert(cap >= 2 && cap <= Queries - used && lists < ListsPerFrame);
                unsigned n = 1;
                const unsigned marks = mode == 0 ? 0 : mode == 1 ? 5 : mode == 2 ? 60 : i % 71;
                for (unsigned k = 0; k < marks; ++k) if (Mark(n, cap)) ++n;
                ++n; // final timestamp
                assert(n <= cap);
                for (unsigned j = used; j < used+n; ++j) {
                    assert(!written[j]); written[j] = true;
                }
                used += n; ++lists;
            }
            assert(lists > 4 && (!detailed ? lists == ListsPerFrame : lists >= Queries / DetailedQueries));
            for (unsigned j = 0; j < Queries; ++j) assert(written[j] == (j < used));
        }
    }
    assert(Capacity(Queries - 2, 0, true) == 2);
    assert(Capacity(Queries - 1, 0, false) == 0);
    assert(Capacity(Queries + 1, 0, true) == 0);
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
