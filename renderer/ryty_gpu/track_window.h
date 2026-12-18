// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace RyDiag {
// DIAG-SGT-925: the presenter owns this state. Capture at most one window at
// a time. Ignore simultaneous keys, auto-repeat and transitions out of focus.
struct TrackWindow {
    unsigned section = 0;
    double end = 0;
    bool held = false;

    bool Update(double time, bool focused, bool open, bool stands) {
        const bool press = focused && !held && open != stands;
        held = open || stands;
        if (section) {
            if (focused && time < end) return false;
            section = 0;
            return true;
        }
        if (!press) return false;
        section = open ? 1u : 2u;
        end = time + 8.0;
        return true;
    }
};
} // namespace RyDiag
