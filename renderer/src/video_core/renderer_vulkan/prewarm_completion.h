// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstddef>
#include <deque>
#include <type_traits>
#include <utility>

namespace Vulkan {

enum class PrewarmOutcome { Full, LibrariesOnly, Failed, Cancelled };

// The caller must own the single atomic build/cancel claim and have published
// its future before notifying. Only a successful complete pipeline is proof
// for the persistent ledger. Optional bookkeeping must not strand progress.
template <class Record, class Notify, class Done>
void PublishPrewarmCompletion(PrewarmOutcome outcome, bool ledger_enabled,
                              Record&& record, Notify&& notify, Done&& done) {
    if (ledger_enabled && outcome == PrewarmOutcome::Full) {
        try {
            record();
        } catch (...) {
            // Cache metadata is optional; retry another startup.
        }
    }
    if (outcome != PrewarmOutcome::Cancelled) {
        try {
            notify();
        } catch (...) {
            // A draw can still take the already-published pending build.
        }
    }
    done();
}

inline constexpr std::size_t PrewarmAdoptionBudget = 32;

// The consumer holds the completion queue lock. Zero means splash drain.
// In gameplay, avoid unbounded work under the graphics lookup lock.
template <class T>
void TakePrewarmBatch(std::deque<T>& queued, std::deque<T>& batch, std::size_t limit) {
    static_assert(std::is_nothrow_move_constructible_v<T>);
    // The destination is an empty, consumer-local queue.
    if (limit == 0 || queued.size() <= limit) {
        batch.swap(queued);
        return;
    }
    while (batch.size() < limit) {
        try {
            batch.push_back(std::move(queued.front()));
        } catch (...) {
            // With weak_ptr entries the move cannot throw. Keep the rest for next call.
            break;
        }
        queued.pop_front();
    }
}

} // namespace Vulkan
