// SPDX-License-Identifier: GPL-2.0-or-later
// DIAG-SGT-925: exercise the same state machine as the presenter.
#include "ryty_gpu/track_window.h"
#include <cassert>
int main() {
    RyDiag::TrackWindow w;
    assert(!w.Update(0, true, true, true));
    assert(!w.Update(1, true, false, false));
    assert(w.Update(2, true, false, true) && w.section == 2);
    assert(!w.Update(3, true, false, false));
    assert(!w.Update(4, true, true, false) && w.section == 2);
    assert(w.Update(10, true, true, false) && !w.section);
    assert(!w.Update(11, true, true, false));
    assert(!w.Update(12, true, false, false));
    assert(w.Update(13, true, true, false) && w.section == 1);
    assert(w.Update(14, false, false, false) && !w.section);
    assert(!w.Update(15, false, false, true));
}
