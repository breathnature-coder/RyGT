// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "ryty_gpu/native/rhi/barrier_scope.h"

namespace Native {
// PERF-SGT-921: the two pre-copy waits are adjacent; the broader source wait
// already covers the shared gather scratch's previous compute/transfer use.
// The post-copy wait can also order the shared untile scratch's previous use
// before the next compute dispatch, but only across the CPU-only setup below
// RecordUploads' source callback.
struct LocalUploadBarrierPlan {
    u32 gather_extra_wait{};
    bool separate_source_wait{};
    u32 post_copy_wait{};
    bool orders_untile_scratch{};
};

constexpr LocalUploadBarrierPlan PlanLocalUploadBarriers(bool combine) noexcept {
    return {combine ? Rhi::ScopeAll : Rhi::ScopeNone, !combine,
            combine ? u32(Rhi::ScopeTransfer | Rhi::ScopeCompute) : u32(Rhi::ScopeTransfer),
            combine};
}

// The ordinary gather path keeps the original two-stage scratch reuse wait.
constexpr u32 UploadGatherWaitScope(u32 extra_wait) noexcept {
    return Rhi::ScopeCompute | Rhi::ScopeTransfer | extra_wait;
}

// A per-upload receipt, never cached across uploads/submissions. Only a
// source callback that has just issued the combined post-copy barrier may
// construct it. A different command list or effective source loses proof.
struct UntileScratchOrderReceipt {
    const void* list{};
    const void* source{};

    constexpr bool Matches(const void* current_list, const void* current_source) const noexcept {
        return list && source && list == current_list && source == current_source;
    }
};

constexpr bool NeedsUntileScratchBarrier(bool shared, const UntileScratchOrderReceipt& proof,
                                         const void* list, const void* source) noexcept {
    return shared && !proof.Matches(list, source);
}
} // namespace Native
