// SPDX-License-Identifier: GPL-2.0-or-later
// PERF-GT7-931: the GT7 Release defaults to the measured D path. E is opt-in.
// A setting is read only once, before selecting a shader store.
#pragma once

#include <cstdlib>
#ifdef RYTY_GPU
#include "common/game_title.h"
#endif

namespace Common {
inline unsigned Gt7NativeInputMode() {
    static const unsigned mode = [] {
#ifdef RYTY_GPU
        if (!IsGt7()) return 0u;
        constexpr unsigned default_mode = 1u;
#else
        constexpr unsigned default_mode = 0u;
#endif
        const char* value = std::getenv("SHADGT_GT7_NATIVE_INPUTS");
        if (!value || !*value) return default_mode;
        if (value[1] != '\0') return 0u;
        return value[0] == '2' ? 2u : value[0] == '1' ? 1u : 0u;
    }();
    return mode;
}

inline bool Gt7NativeInputsRequested() {
    return Gt7NativeInputMode() != 0;
}

// PERF-GT7-932: F uses the D translation and changes only pipeline construction.
// Never allow the experiment to leak into GT Sport, standalone builds, C or E.
inline bool Gt7TessFragmentRequested() {
#ifdef RYTY_GPU
    static const bool requested = [] {
        const char* p = std::getenv("SHADGT_GT7_TESS_FRAGMENT");
        return p && p[0] == '1' && p[1] == 0 && Gt7NativeInputMode() == 1;
    }();
    return requested;
#else
    return false;
#endif
}
// PERF-GT7-935: H is a strict opt-in over the unchanged F shader translation.
inline bool Gt7HotColourRequested() {
#ifdef RYTY_GPU
    static const bool requested = [] {
        const char* p = std::getenv("SHADGT_GT7_HOT_COLOUR");
        return Gt7TessFragmentRequested() && p && p[0] == '1' && p[1] == 0;
    }();
    return requested;
#else
    return false;
#endif
}
// PERF-GT7-938: H plus the targeted uniform flatbuf experiment.
inline bool Gt7UniformFlatRequested() {
#ifdef RYTY_GPU
    static const bool requested = [] {
        const char* p = std::getenv("SHADGT_GT7_UNIFORM_FLAT");
        return Gt7HotColourRequested() && p && p[0] == '1' && p[1] == 0;
    }();
    return requested;
#else
    return false;
#endif
}
} // namespace Common
