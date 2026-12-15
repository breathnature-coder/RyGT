// SPDX-License-Identifier: GPL-2.0-or-later
#include "ryty_gpu/native/local_upload_barrier_batch.h"
#include "ryty_gpu/native/local_tiled_source_policy.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <iostream>
#include <vector>

namespace {
using namespace Native;
using namespace Native::Rhi;
struct Command {
    unsigned operation{}; // 0 = barrier, otherwise index of an actual GPU/host access
    u32 wait{}, hold{}, stage{};
};

struct Trace {
    std::vector<Command> commands;
    void Barrier(u32 wait, u32 hold) { commands.push_back({0, wait, hold, 0}); }
    void Access(unsigned id, u32 stage) { commands.push_back({id, 0, 0, stage}); }
};

// Model the actual caller contract: the source callback emits a gather copy and
// its post-copy wait, then only CPU work intervenes before the untile dispatch.
Trace Record(bool combine, bool localized, bool shared, bool same_list, bool same_source) {
    int list{}, other_list{}, local{}, other_source{};
    Trace result;
    const auto plan = PlanLocalUploadBarriers(combine);
    UntileScratchOrderReceipt proof;
    result.Access(1, ScopeHost);     // source produced by CPU
    result.Access(2, ScopeDraw);     // source produced by a previous draw
    result.Access(3, ScopeCompute);  // previous compute use of gather/untile scratch
    result.Access(4, ScopeTransfer); // previous copy use of gather/untile scratch
    if (localized) {
        result.Barrier(UploadGatherWaitScope(plan.gather_extra_wait), ScopeTransfer);
        if (plan.separate_source_wait) result.Barrier(ScopeAll, ScopeTransfer);
        result.Access(5, ScopeTransfer); // copy source -> local gather
        result.Barrier(plan.post_copy_wait, ScopeCompute | ScopeTransfer);
        if (plan.orders_untile_scratch) proof = {&list, &local};
    }
    if (NeedsUntileScratchBarrier(shared, proof, same_list ? &list : &other_list,
                                  same_source ? &local : &other_source)) {
        result.Barrier(ScopeCompute | ScopeTransfer, ScopeCompute);
    }
    result.Access(6, ScopeCompute);  // untile using shared or temporary scratch
    result.Barrier(ScopeCompute, ScopeTransfer);
    result.Access(7, ScopeTransfer); // copy untiled data to texture
    result.Barrier(ScopeTransfer, ScopeDraw | ScopeCompute);
    result.Access(8, ScopeDraw);
    result.Access(9, ScopeCompute);
    return result;
}

// For every pair of operations, compute the stage-scoped dependency relation
// (including transitive chains) independently of the planner. A source stage in
// a wait and later destination stage in its hold establishes a dependency;
// the Vulkan RHI uses the same memory access masks for each such stage.
using Edges = std::array<std::array<bool, 10>, 10>;
Edges DependencyEdges(const Trace& trace) {
    Edges edges{};
    const auto& cmds = trace.commands;
    for (std::size_t n = 0; n < cmds.size(); ++n) {
        const auto& barrier = cmds[n];
        if (barrier.operation) continue;
        for (std::size_t i = 0; i < n; ++i) {
            if (!cmds[i].operation || !(cmds[i].stage & barrier.wait)) continue;
            for (std::size_t j = n + 1; j < cmds.size(); ++j) {
                if (cmds[j].operation && (cmds[j].stage & barrier.hold)) {
                    edges[cmds[i].operation][cmds[j].operation] = true;
                }
            }
        }
    }
    for (std::size_t k = 1; k < edges.size(); ++k)
        for (std::size_t i = 1; i < edges.size(); ++i)
            for (std::size_t j = 1; j < edges.size(); ++j)
                edges[i][j] = edges[i][j] || (edges[i][k] && edges[k][j]);
    return edges;
}

std::size_t CountBarriers(const Trace& trace) {
    return std::count_if(trace.commands.begin(), trace.commands.end(),
                         [](const auto& c) { return c.operation == 0; });
}

void CheckPlan() {
    for (unsigned mask = 0; mask < 16; ++mask) {
        const bool local = mask & 1, shared = mask & 2, list = mask & 4, source = mask & 8;
        const auto legacy = Record(false, local, shared, list, source);
        const auto fast = Record(true, local, shared, list, source);
        const auto old_edges = DependencyEdges(legacy), new_edges = DependencyEdges(fast);
        for (std::size_t i = 1; i < old_edges.size(); ++i)
            for (std::size_t j = 1; j < old_edges.size(); ++j)
                assert(!old_edges[i][j] || new_edges[i][j]);
        std::vector<unsigned> old_ops, new_ops;
        for (const auto& c : legacy.commands) if (c.operation) old_ops.push_back(c.operation);
        for (const auto& c : fast.commands) if (c.operation) new_ops.push_back(c.operation);
        assert(old_ops == new_ops);
        const auto saved = local ? (shared && list && source ? 2u : 1u) : 0u;
        assert(CountBarriers(legacy) == CountBarriers(fast) + saved);
        if (local) {
            // Explicit gather source RAW, prior scratch WAR, and dispatch->copy RAW.
            assert(new_edges[1][5] && new_edges[2][5] && new_edges[3][5] && new_edges[4][5]);
            assert(new_edges[5][6] && new_edges[3][6] && new_edges[4][6]);
            assert(new_edges[6][7] && new_edges[7][8] && new_edges[7][9]);
        }
    }
    // Excluding the final upload-batch visibility wait, shared local staging
    // once cost five barriers and now requires three.
    std::size_t legacy_waits = 0, batched_waits = 0;
    for (unsigned upload = 0; upload < 1000; ++upload) {
        legacy_waits += CountBarriers(Record(false, true, true, true, true)) - 1;
        batched_waits += CountBarriers(Record(true, true, true, true, true)) - 1;
    }
    assert(legacy_waits == 5000 && batched_waits == 3000);
    std::cout << "16 upload paths preserve every legacy dependency and data-operation order; "
                 "1000 eligible tiled uploads: 5000 -> 3000 per-upload waits\n";
}

void CheckAdmission() {
    // The proof is intentionally local, not inferred from descriptor kind.
    int list{}, source{}, other{};
    UntileScratchOrderReceipt proof{};
    assert(NeedsUntileScratchBarrier(true, proof, &list, &source));
    proof = {&list, &source};
    assert(!NeedsUntileScratchBarrier(true, proof, &list, &source));
    assert(NeedsUntileScratchBarrier(true, proof, &other, &source));
    assert(NeedsUntileScratchBarrier(true, proof, &list, &other));
    assert(NeedsUntileScratchBarrier(true, proof, nullptr, &source));
    assert(NeedsUntileScratchBarrier(true, proof, &list, nullptr));
    assert(!NeedsUntileScratchBarrier(false, {}, nullptr, nullptr));

    constexpr u64 large = 4ull << 20;
    assert(PreferLocalTiledSource(large, true, 0x10de, 2, 0, large));
    assert(PreferLocalTiledSource(large, true, 0x10de, 4, 4, large + 4));
    assert(!PreferLocalTiledSource(large - 4, true, 0x10de, 2, 0, large));
    assert(!PreferLocalTiledSource(large, true, 0x1002, 2, 0, large));
    assert(!PreferLocalTiledSource(large, false, 0x10de, 2, 0, large));
    assert(!PreferLocalTiledSource(large, true, 0x10de, 1, 0, large));
    assert(!PreferLocalTiledSource(large, true, 0x10de, 2, 4, large));
    assert(UploadGatherWaitScope(ScopeNone) == (ScopeCompute | ScopeTransfer));
    std::cout << "NVIDIA size/vendor/source gates, allocation fallback, and receipt identity passed\n";
}
}

int main() {
    CheckPlan();
    CheckAdmission();
}
