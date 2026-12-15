// SPDX-License-Identifier: GPL-2.0-or-later
#include "ryty_gpu/native/timeline_poll.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <deque>
#include <iostream>
#include <random>
#include <thread>
#include <vector>

namespace {
using Native::TimelinePollResult;
void CheckPublication() {
    std::atomic<std::uint64_t> known{0};
    Native::PublishCompletedTick(known, 9);
    Native::PublishCompletedTick(known, 2);
    assert(known.load() == 9);
    constexpr std::uint64_t Limit = 100000;
    std::atomic<unsigned> finished{0};
    std::vector<std::thread> publishers;
    for (unsigned i = 0; i < 8; ++i) {
        publishers.emplace_back([&, i] {
            std::mt19937_64 rng(914 + i);
            for (unsigned n = 0; n < 25000; ++n)
                Native::PublishCompletedTick(known, rng() % Limit);
            Native::PublishCompletedTick(known, Limit + i);
            finished.fetch_add(1, std::memory_order_release);
        });
    }
    std::uint64_t previous = known.load(std::memory_order_acquire);
    while (finished.load(std::memory_order_acquire) != publishers.size()) {
        const auto now = known.load(std::memory_order_acquire);
        assert(now >= previous);
        previous = now;
        std::this_thread::yield();
    }
    for (auto& thread : publishers) thread.join();
    assert(known.load() == Limit + 7);
    std::cout << "200000 concurrent observations: monotonic maximum preserved\n";
}
void CheckPolls() {
    std::uint64_t known = 0, published = 1, actual = 0;
    unsigned queries = 0;
    auto poll = [&](std::uint64_t tick, bool& queried) {
        return Native::PollSubmittedCompletion(tick, queried,
            [&] { return known; }, [&] { return published; }, [&] {
                ++queries; known = actual; return known;
            });
    };
    for (unsigned i = 0; i < 1024; ++i) {
        bool queried = false;
        assert(poll(2, queried) == TimelinePollResult::NotYetSubmitted && !queried);
    }
    assert(queries == 0);
    published = 2;
    {
        bool queried = false;
        assert(poll(2, queried) == TimelinePollResult::QueriedPending && queried);
        assert(poll(2, queried) == TimelinePollResult::AlreadyPolled);
        actual = 2;
        assert(poll(2, queried) == TimelinePollResult::AlreadyPolled);
    }
    {
        bool queried = false;
        assert(poll(2, queried) == TimelinePollResult::QueriedComplete && queried);
        assert(poll(2, queried) == TimelinePollResult::CachedComplete);
    }
    // Cached device observation wins even if submit publication lags.
    known = actual = 3;
    {
        bool queried = false;
        assert(poll(3, queried) == TimelinePollResult::CachedComplete && !queried);
    }
    std::cout << "1024 unsubmitted polls -> 0 driver queries; verified completion required\n";

    std::mt19937_64 rng(914);
    known = published = actual = 0;
    std::uint64_t really_submitted = 0;
    bool queried = false;
    for (unsigned i = 0; i < 100000; ++i) {
        switch (rng()%6) {
        case 0: really_submitted += rng()%4; break;
        case 1: published = really_submitted; break;
        case 2: actual += std::min<std::uint64_t>(really_submitted - actual, rng()%4); break;
        case 3: known = actual; break;
        case 4: queried = false; break;
        default: {
            const auto target = rng()%(really_submitted+5);
            const auto previous_queries = queries;
            const auto result = poll(target, queried);
            if (Native::CompletionObserved(result)) assert(target <= actual && target <= known);
            if (result == TimelinePollResult::NotYetSubmitted) assert(previous_queries == queries);
            assert(queries - previous_queries <= 1);
        } break;
        }
    }
    // Preserve FIFO callback order even if a later tick is already known ready.
    known = published = actual = 0;
    std::deque<std::uint64_t> pending{1, 2, 4, 3, 4};
    std::vector<std::uint64_t> callbacks;
    for (std::uint64_t tick = 0; tick <= 4; ++tick) {
        published = actual = tick;
        const auto before = queries;
        bool queried = false;
        while (!pending.empty() && Native::CompletionObserved(poll(pending.front(), queried))) {
            assert(pending.front() <= actual);
            callbacks.push_back(pending.front());
            pending.pop_front();
        }
        assert(queries-before <= 1);
    }
    assert(pending.empty() && (callbacks == std::vector<std::uint64_t>{1,2,4,3,4}));
    std::cout << "100000 timeline events and FIFO completion order passed\n";
}
void CheckReuse() {
    std::array<std::uint64_t, 4> ticks{1, 2, 10, 11};
    unsigned queries = 0;
    auto found = Native::SelectReadyResource(ticks, 2, 2, [&] { ++queries; return 11; });
    assert(found == 0 && queries == 0);
    found = Native::SelectReadyResource(ticks, 2, 0, [&] { ++queries; return 2; });
    // The prior value-captured search missed both newly completed entries.
    assert(found == 0 && queries == 1);
    found = Native::SelectReadyResource(ticks, 2, 0, [&] { ++queries; return 0; });
    assert(!found && queries == 2);
    found = Native::SelectReadyResource(std::span<const std::uint64_t>{}, 0, 0,
                                        [&] { ++queries; return 0; });
    assert(!found && queries == 2);

    std::mt19937_64 rng(914);
    for (unsigned i = 0; i < 50000; ++i) {
        std::vector<std::uint64_t> entries(rng()%64);
        for (auto& e : entries) e = rng()%100;
        const std::size_t hint = entries.empty()?0:rng()%entries.size();
        const auto cached = rng()%100;
        const auto fresh = cached + rng()%20;
        const auto oracle = [&](std::uint64_t done) -> std::optional<std::size_t> {
            for (std::size_t offset = 0; offset < entries.size(); ++offset) {
                const auto j = (hint + offset)%entries.size();
                if (entries[j] <= done) return j;
            }
            return std::nullopt;
        };
        const auto expected_cached = oracle(cached), expected_fresh = oracle(fresh);
        queries = 0;
        const auto actual = Native::SelectReadyResource(entries, hint, cached, [&] {
            ++queries; return fresh;
        });
        assert(actual == (expected_cached ? expected_cached : expected_fresh));
        assert(queries == (entries.empty() || expected_cached ? 0u : 1u));
        if (actual) assert(entries[*actual] <= fresh);
    }
    std::cout << "50000 resource-pool layouts: fresh tick reuse, wrapped scan and no premature reuse passed\n";
}
}
int main() {
    CheckPublication();
    CheckPolls();
    CheckReuse();
}
