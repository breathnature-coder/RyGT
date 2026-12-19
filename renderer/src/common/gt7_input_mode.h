// SPDX-License-Identifier: GPL-2.0-or-later
// PERF-GT7-930: opt in per process. The baseline keeps its original stores.
#pragma once

#include <cstdlib>

namespace Common {
inline bool Gt7NativeInputsRequested() {
    static const bool on = [] {
        const char* value = std::getenv("SHADGT_GT7_NATIVE_INPUTS");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    return on;
}
} // namespace Common
