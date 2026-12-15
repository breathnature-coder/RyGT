// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/pipeline_cache_hot_path.h"

#include <array>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <memory>
#include <random>
#include <thread>
#include <unordered_map>

namespace {
using Vulkan::FindOrInsertPipelineSlot;
using Vulkan::PipelineRetentionStamp;
using Time = PipelineRetentionStamp::Time;
using Clock = PipelineRetentionStamp::Clock;
Time Stamp(std::int64_t n) { return Time{Clock::duration{n}}; }

struct Object {
    PipelineRetentionStamp stamp;
    Time legacy_parallel{};
};

void CheckRetention() {
    std::array<std::unique_ptr<Object>, 32> objects{};
    std::unordered_map<const Object*, Time> previous;
    std::mt19937 rng(923);
    std::size_t cache_uses = 0, trims = 0;
    for (int i = 0; i < 100000; ++i) {
        auto& object = objects[rng() % objects.size()];
        if (!object) object = std::make_unique<Object>();
        // Allow older coarse cache samples than newer parallel samples.
        const Time time = Stamp(i - static_cast<int>(rng() % 100));
        switch (rng() % 5) {
        case 0:
        case 1:
            previous[object.get()] = time;
            object->stamp.NoteCacheUse(time);
            ++cache_uses;
            break;
        case 2:
            object->legacy_parallel = time;
            object->stamp.NoteParallelUse(time);
            break;
        case 3: {
            const auto found = previous.find(object.get());
            const auto actual = object->stamp.LastCacheUse();
            assert(actual.has_value() == (found != previous.end()));
            if (actual) {
                const auto expected = std::max(found->second, object->legacy_parallel);
                assert(*actual == expected);
                const Time cutoff = Stamp(i - 50);
                assert((*actual < cutoff) == (expected < cutoff));
            }
            ++trims;
            break;
        }
        case 4:
            previous.erase(object.get());
            object.reset();
            break;
        }
    }

    // No prior map entry: even a parallel use doesn't admit an unadopted object.
    PipelineRetentionStamp unadopted;
    unadopted.NoteParallelUse(Stamp(1000));
    assert(!unadopted.LastCacheUse());
    unadopted.NoteCacheUse(Stamp(10));
    assert(unadopted.LastCacheUse() == Stamp(1000));
    unadopted.NoteCacheUse(Stamp(1200));
    assert(unadopted.LastCacheUse() == Stamp(1200));
    unadopted.NoteParallelUse(Stamp(20));
    assert(unadopted.LastCacheUse() == Stamp(1200));

    // Real concurrent shared-lookup writes, then exclusive inspection after joining.
    PipelineRetentionStamp shared;
    shared.NoteCacheUse(Stamp(500000));
    std::array<std::thread, 4> workers;
    for (unsigned t = 0; t < workers.size(); ++t) {
        workers[t] = std::thread([&, t] {
            for (unsigned i = 0; i < 10000; ++i) shared.NoteParallelUse(Stamp(t * 10000 + i));
        });
    }
    for (auto& worker : workers) worker.join();
    assert(shared.LastCacheUse() == Stamp(500000));
    shared.NoteParallelUse(Stamp(600000));
    assert(shared.LastCacheUse() == Stamp(600000));
    std::cout << "100000 retention events; " << cache_uses << " cache-use map writes removed; "
              << trims << " exact retirement comparisons; shared writers verified\n";
}

struct CountingMap {
    std::unordered_map<int, int> storage;
    std::size_t lookups{};
    auto find(int k) { ++lookups; return storage.find(k); }
    auto end() { return storage.end(); }
    bool contains(int k) { ++lookups; return storage.contains(k); }
    auto try_emplace(int k) { ++lookups; return storage.try_emplace(k, 0); }
};

void CheckLookup() {
    CountingMap old_cache, new_cache;
    // Existing null/empty entries must be treated exactly as existing slots.
    for (int k = 0; k < 128; ++k) {
        old_cache.storage[k] = new_cache.storage[k] = k % 4 == 0 ? 0 : k;
    }
    std::mt19937 rng(923);
    unsigned old_defer_calls{}, new_defer_calls{}, skipped{}, inserted{};
    for (int i = 0; i < 100000; ++i) {
        const int key = static_cast<int>(rng() % 256);
        const bool async_mode = rng() % 4 != 0;
        const bool defer = rng() % 2 != 0;
        bool old_skip = false, old_insert = false;
        int old_value = 0;
        if (async_mode && !old_cache.contains(key)) {
            ++old_defer_calls;
            old_skip = defer;
        }
        if (!old_skip) {
            auto [it, made] = old_cache.try_emplace(key);
            old_insert = made;
            old_value = it->second;
            if (made) it->second = i;
        }
        auto slot = FindOrInsertPipelineSlot(new_cache, key, async_mode, [&] {
            ++new_defer_calls;
            return defer;
        });
        assert(slot.has_value() == !old_skip);
        if (slot) {
            auto [it, made] = *slot;
            assert(it->first == key && it->second == old_value && made == old_insert);
            if (made) { it->second = i; ++inserted; }
        } else ++skipped;

        // Erasing/rebuilding the same key must not keep a stale iterator or value.
        if (i % 7 == 0) {
            old_cache.storage.erase(key);
            new_cache.storage.erase(key);
        }
    }
    assert(old_cache.storage == new_cache.storage && old_defer_calls == new_defer_calls);
    assert(new_cache.lookups < old_cache.lookups);
    std::cout << "100000 mixed pipeline lookups: " << old_cache.lookups << " -> "
              << new_cache.lookups << " primary-map operations; " << skipped
              << " deferred, " << inserted << " inserted; exact results\n";

    CountingMap old_hit, new_hit;
    old_hit.storage.emplace(7, 99);
    new_hit.storage.emplace(7, 99);
    for (unsigned i = 0; i < 10000; ++i) {
        assert(old_hit.contains(7));
        assert(old_hit.try_emplace(7).first->second == 99);
        const auto slot = FindOrInsertPipelineSlot(new_hit, 7, true, [] {
            assert(false && "a hit must never run the missing path");
            return true;
        });
        assert(slot && !slot->second && slot->first->second == 99);
    }
    assert(old_hit.lookups == 20000 && new_hit.lookups == 10000);
    std::cout << "10000 warm async graphics hits: 20000 -> 10000 primary-map operations\n";
}
}

int main() {
    CheckRetention();
    CheckLookup();
}
