// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace Native {
// PERF-SGT-914: device counter observations are monotonic lower bounds.
// A competing publisher does not require another driver query. Publish the
// maximum of the observations, without ever moving the timeline backward.
inline void PublishCompletedTick(std::atomic<std::uint64_t>& completed,
                                 std::uint64_t observed) noexcept {
    auto previous = completed.load(std::memory_order_acquire);
    while (previous < observed &&
           !completed.compare_exchange_weak(previous, observed,
                std::memory_order_acq_rel, std::memory_order_acquire)) {}
}

enum class TimelinePollResult {
    CachedComplete,
    NotYetSubmitted,
    AlreadyPolled,
    QueriedPending,
    QueriedComplete
};

inline bool CompletionObserved(TimelinePollResult result) noexcept {
    return result == TimelinePollResult::CachedComplete ||
           result == TimelinePollResult::QueriedComplete;
}

// Only for opportunistic checks, never an explicit fence wait. The producer's
// submitted tick may lag the GPU: that can defer a check, never certify a
// completion. A query is still required for a submitted but unknown tick.
template<class Known, class Submitted, class Query>
TimelinePollResult PollSubmittedCompletion(std::uint64_t target, bool& queried,
                                           Known&& known, Submitted&& submitted, Query&& query) {
    if (known() >= target) return TimelinePollResult::CachedComplete;
    if (submitted() < target) return TimelinePollResult::NotYetSubmitted;
    if (queried) return TimelinePollResult::AlreadyPolled;
    queried = true;
    return query() >= target ? TimelinePollResult::QueriedComplete
                             : TimelinePollResult::QueriedPending;
}

// Round-robin reuse by a real observed completion tick. Search the wrapped
// prefix before calling the driver. After a refresh, use its NEW tick (the
// previous ResourcePool lambda captured the pre-refresh tick by value).
inline std::optional<std::size_t> FindReadyResource(std::span<const std::uint64_t> ticks,
        std::size_t hint, std::uint64_t completed) noexcept {
    if (ticks.empty()) return std::nullopt;
    if (hint >= ticks.size()) hint = 0;
    for (std::size_t i = hint; i < ticks.size(); ++i)
        if (ticks[i] <= completed) return i;
    for (std::size_t i = 0; i < hint; ++i)
        if (ticks[i] <= completed) return i;
    return std::nullopt;
}

template<class Refresh>
std::optional<std::size_t> SelectReadyResource(std::span<const std::uint64_t> ticks,
        std::size_t hint, std::uint64_t completed, Refresh&& refresh) {
    if (ticks.empty()) return std::nullopt;
    if (auto found = FindReadyResource(ticks, hint, completed)) return found;
    const std::uint64_t fresh = refresh();
    return fresh > completed ? FindReadyResource(ticks, hint, fresh) : std::nullopt;
}
} // namespace Native
