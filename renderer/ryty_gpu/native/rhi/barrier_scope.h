// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "common/types.h"

namespace Native::Rhi {
// PERF-SGT-921: share the actual RHI barrier masks with the CPU-only planner/test.
/// What a barrier waits for and what it holds back (global: all resources).
enum BarrierScope : u32 {
    ScopeNone = 0,
    ScopeDraw = 1 << 0,     ///< vertex .. colour/depth output of draws
    ScopeCompute = 1 << 1,  ///< compute shaders
    ScopeTransfer = 1 << 2, ///< copies and clears
    ScopeHost = 1 << 3,     ///< CPU access of mapped memory
    ScopeAll = 0xf,
};
} // namespace Native::Rhi
