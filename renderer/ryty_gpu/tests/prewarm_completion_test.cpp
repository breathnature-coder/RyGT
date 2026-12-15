// SPDX-License-Identifier: GPL-2.0-or-later
#include "src/video_core/renderer_vulkan/prewarm_completion.h"
#include "src/video_core/renderer_vulkan/stale_pipeline_builds.h"

#include <atomic>
#include <cassert>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <thread>

using namespace Vulkan;

struct Build {
    std::promise<void> promise;
    std::shared_future<void> done = promise.get_future().share();
    std::atomic<bool> started{};
};

int main() {
    // The same completion policy used by FinishBuild and CancelBuild.
    for (const auto outcome : {PrewarmOutcome::Full, PrewarmOutcome::LibrariesOnly,
                               PrewarmOutcome::Failed, PrewarmOutcome::Cancelled}) {
        for (bool enabled : {false, true}) {
            int recorded = 0, notified = 0, completed = 0;
            PublishPrewarmCompletion(outcome, enabled, [&] {
                assert(completed == 0);
                ++recorded;
            }, [&] {
                assert(completed == 0);
                ++notified;
            }, [&] { ++completed; });
            assert(recorded == (enabled && outcome == PrewarmOutcome::Full ? 1 : 0));
            assert(notified == (outcome == PrewarmOutcome::Cancelled ? 0 : 1));
            assert(completed == 1);
        }
    }
    // Cache bookkeeping allocation failures must not stall startup progress.
    int progress = 0, attempted = 0;
    PublishPrewarmCompletion(PrewarmOutcome::Full, true,
        [] { throw std::bad_alloc{}; },
        [&] { ++attempted; throw std::bad_alloc{}; }, [&] { ++progress; });
    assert(progress == 1 && attempted == 1);

    // A queue worker encounters an already-claimed (but unfinished) draw build.
    // It cannot account or adopt the build, even if the future is still pending.
    Build claimed;
    assert(!claimed.started.exchange(true));
    std::atomic<int> completed{}, recorded{}, notified{};
    auto publish = [&](Build& b, PrewarmOutcome outcome) {
        PublishPrewarmCompletion(outcome, true, [&] { ++recorded; }, [&] {
            assert(b.done.wait_for(std::chrono::seconds{0}) == std::future_status::ready);
            ++notified;
        }, [&] { ++completed; });
    };
    auto worker = [&](Build& b) {
        if (b.started.exchange(true)) return;
        b.promise.set_value();
        publish(b, PrewarmOutcome::Full);
    };
    std::thread background{[&] { worker(claimed); }};
    background.join();
    assert(completed == 0 && notified == 0);
    claimed.promise.set_value();
    publish(claimed, PrewarmOutcome::Full);
    assert(completed == 1 && recorded == 1 && notified == 1);

    Build failed;
    assert(!failed.started.exchange(true));
    failed.promise.set_exception(std::make_exception_ptr(std::runtime_error("driver")));
    completed = recorded = notified = 0;
    publish(failed, PrewarmOutcome::Failed);
    assert(completed == 1 && recorded == 0 && notified == 1);
    try {
        failed.done.get();
        assert(false);
    } catch (const std::runtime_error&) {
    }

    // Competing cancellation and worker claims account exactly one terminal outcome.
    for (int i = 0; i < 256; ++i) {
        Build b;
        completed = recorded = notified = 0;
        std::thread worker_thread{[&] { worker(b); }};
        std::thread cancel_thread{[&] {
            if (CancelUnstartedPipeline(b)) publish(b, PrewarmOutcome::Cancelled);
        }};
        worker_thread.join();
        cancel_thread.join();
        assert(completed == 1);
        assert(recorded == notified && recorded <= 1);
        assert(b.done.wait_for(std::chrono::seconds{0}) == std::future_status::ready);
    }

    // Bounded gameplay adoption preserves FIFO, does not strand the tail,
    // and permits the splash to drain all remaining entries immediately.
    std::deque<int> queued, batch;
    for (int i = 0; i < 1001; ++i) queued.push_back(i);
    int expected = 0;
    for (int call = 0; call < 3; ++call) {
        TakePrewarmBatch(queued, batch, PrewarmAdoptionBudget);
        assert(batch.size() == PrewarmAdoptionBudget);
        for (int n : batch) assert(n == expected++);
        batch.clear();
    }
    TakePrewarmBatch(queued, batch, 0);
    assert(queued.empty() && batch.size() == 1001 - 3 * PrewarmAdoptionBudget);
    for (int n : batch) assert(n == expected++);
    assert(expected == 1001);
    batch.clear();
    TakePrewarmBatch(queued, batch, PrewarmAdoptionBudget);
    assert(batch.empty());
    std::cout << "prewarm completion: proof, cancellation race and bounded FIFO passed\n";
}
