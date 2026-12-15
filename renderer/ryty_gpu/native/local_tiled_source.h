// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "ryty_gpu/native/image_registry.h"
#include "ryty_gpu/native/local_tiled_source_policy.h"
#include <cstdlib>
namespace Native {
inline ImageRegistry::UploadSource LocalTiledSource(
    ImageRegistry& registry, Rhi::CommandList& list, ImageRegistry::UploadSource source,
    u64 size, bool tiled, u32 vendor) {
    source.untile_order = {}; // never inherit proof from an earlier source
    if (!source.buffer || !PreferLocalTiledSource(size,tiled,vendor,source.kind,
                                                 source.offset,source.buffer->Size())) return source;
    // PERF-SGT-921: the gather pre-wait and source-read wait have the same
    // destination scope, so record their union. The post-gather dependency
    // additionally covers the untile scratch's previous compute/transfer use.
    static const bool combine = [] {
        const char* env = std::getenv("SHADGT_NATIVE_UPLOAD_BARRIER_BATCH");
        return !(env && env[0] == '0');
    }();
    const auto barriers = PlanLocalUploadBarriers(combine);
    auto* local = registry.AcquireUploadGatherScratch(list, size, barriers.gather_extra_wait);
    if (!local) return source; // Optional optimization: keep the complete original source.
    if (barriers.separate_source_wait) {
        list.Barrier(Rhi::ScopeAll, Rhi::ScopeTransfer);
    }
#ifndef NDEBUG
    else {
        ++registry.GetUploadStats().local_gather_barriers_merged;
    }
#endif
    list.CopyBuffer(source.buffer,source.offset,local,0,size);
    list.Barrier(barriers.post_copy_wait, Rhi::ScopeCompute | Rhi::ScopeTransfer);
    source.buffer = local; source.offset = 0;
    if (barriers.orders_untile_scratch) {
        source.untile_order = {&list, local};
    }
    // CPU-frozen data remains kind 4; imported guest data is now a GPU gather.
    if (source.kind == 2) source.kind = 3;
    return source; // Original keep-alive buffers survive through GPU completion.
}
}
