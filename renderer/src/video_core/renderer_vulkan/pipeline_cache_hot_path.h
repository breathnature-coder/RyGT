// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <optional>
#include <utility>

namespace Vulkan {

// PERF-SGT-923: cache lookup/adoption and retirement are protected by the
// pipeline cache's exclusive lookup lock. Parallel prepared draws record
// their use under its shared lock, so keep that independent timestamp atomic.
// This is the former pointer-keyed map entry, co-located with its owner; an
// unadopted pipeline is still not an age-based retirement candidate.
class PipelineRetentionStamp {
public:
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;

    void NoteCacheUse(Time now) {
        cache_use = now;
    }

    void NoteParallelUse(Time now) {
        parallel_use.store(now.time_since_epoch().count(), std::memory_order_relaxed);
    }

    // Only with exclusive lookup lock, just as the old map read was.
    std::optional<Time> LastCacheUse() const {
        if (!cache_use) return std::nullopt;
        const Time parallel{Clock::duration{parallel_use.load(std::memory_order_relaxed)}};
        return std::max(*cache_use, parallel);
    }

private:
    std::optional<Time> cache_use;
    std::atomic<Clock::duration::rep> parallel_use{0};
};

// PERF-SGT-923: in asynchronous compile mode, a missing slot may need to be
// deferred. For a hit reuse the find iterator instead of hashing the same
// large graphics key again in try_emplace. Do not cache across lookups/locks.
template <typename Map, typename Key, typename DeferMissing>
auto FindOrInsertPipelineSlot(Map& map, const Key& key, bool check_missing,
                              DeferMissing&& defer_missing)
    -> std::optional<decltype(map.try_emplace(key))> {
    if (check_missing) {
        auto it = map.find(key);
        if (it != map.end()) return std::pair{it, false};
        if (std::forward<DeferMissing>(defer_missing)()) return std::nullopt;
    }
    return map.try_emplace(key);
}

} // namespace Vulkan
