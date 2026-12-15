// SPDX-License-Identifier: GPL-2.0-or-later
// PERF-SGT-905: probe-chain correctness, reverse-index lifetimes, and churn benchmark.
#include "ryty_gpu/native/kept_set_table.h"
#include "ryty_gpu/native/kept_set_users.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <random>
#include <unordered_map>
#include <vector>

// Original PERF-GTS-376 table, retained only for the A/B test.
// Rebuild counter and slot-count getter are test instrumentation.
namespace TestOriginal {
// PERF-GTS-376: the descriptor sets kept across command lists, found by the two halves of a
// 128-bit hash of their key. One array, linear probing: a lookup reads one cache line in the
// common case (the node map it replaces read the bucket, the node and the key's words).
template <class Set>
class OriginalTable {
    enum : std::uint8_t { Empty, Full, Removed };
    struct Slot {
        std::uint64_t key = 0, check = 0, layout = 0;
        Set set{};
        std::uint8_t state = Empty;
    };
    std::vector<Slot> slots;
    std::size_t count = 0, removed = 0, rebuilds = 0;

    void Rebuild(std::size_t capacity) {
        ++rebuilds;
        std::vector<Slot> old(capacity);
        old.swap(slots);
        count = removed = 0;
        for (const auto& slot : old) {
            if (slot.state == Full) Insert(slot.key, slot.check, slot.layout, slot.set);
        }
    }

public:
    OriginalTable() : slots(std::size_t{1} << 14) {}

    Set Find(std::uint64_t key, std::uint64_t check) const {
        const std::size_t mask = slots.size() - 1;
        for (std::size_t i = key & mask;; i = (i + 1) & mask) {
            const auto& slot = slots[i];
            if (slot.state == Empty) return {};
            if (slot.state == Full && slot.key == key && slot.check == check) return slot.set;
        }
    }

    void Insert(std::uint64_t key, std::uint64_t check, std::uint64_t layout, Set set) {
        if ((count + removed + 1) * 2 > slots.size()) {
            Rebuild((count + 1) * 4 > slots.size() ? slots.size() * 2 : slots.size());
        }
        const std::size_t mask = slots.size() - 1;
        std::size_t i = key & mask;
        while (slots[i].state == Full) i = (i + 1) & mask;
        if (slots[i].state == Removed) --removed;
        slots[i] = {key, check, layout, set, Full};
        ++count;
    }

    /// Takes the entry out; false when there is none.
    bool Erase(std::uint64_t key, std::uint64_t check, Set& set, std::uint64_t& layout) {
        const std::size_t mask = slots.size() - 1;
        for (std::size_t i = key & mask;; i = (i + 1) & mask) {
            auto& slot = slots[i];
            if (slot.state == Empty) return false;
            if (slot.state == Full && slot.key == key && slot.check == check) {
                set = slot.set;
                layout = slot.layout;
                slot.state = Removed;
                slot.set = Set{};
                --count;
                ++removed;
                return true;
            }
        }
    }

    std::size_t Size() const {
        return count;
    }

    std::size_t SlotCount() const { return slots.size(); }
    std::size_t RebuildCount() const { return rebuilds; }

    void Clear() {
        slots.assign(std::size_t{1} << 14, Slot{});
        count = removed = 0;
    }
};
} // namespace TestOriginal


using U64 = std::uint64_t;
using Table = Native::KeptSetTable<U64>;
using Original = TestOriginal::OriginalTable<U64>;
struct Record {
    U64 key, check, layout, set;
};

static U64 Mix(U64 x) {
    x += 0x9e3779b97f4a7c15ull;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}
static Record Item(U64 id, bool collide = false) {
    return {collide ? ~U64{0} - id % 4 : Mix(id), id, 1000 + id % 16, id + 1};
}
template<class T> static void Insert(T& t, const Record& r) {
    t.Insert(r.key, r.check, r.layout, r.set);
}
template<class T> static void Verify(const T& t, const Record& r) {
    assert(t.Find(r.key, r.check) == r.set);
}
template<class T> static void Erase(T& t, const Record& r) {
    U64 set = 0, layout = 0;
    assert(t.Erase(r.key, r.check, set, layout));
    assert(set == r.set && layout == r.layout);
    assert(t.Find(r.key, r.check) == 0);
}

static void WrapAndCollision() {
    Table t;
    std::vector<Record> items;
    for (U64 i = 1; i <= 256; ++i) {
        // All homes are at the last few slots; force long wrapped clusters.
        items.push_back(Item(i, true));
        Insert(t, items.back());
    }
    for (std::size_t i = 0; i < items.size(); i += 2) Erase(t, items[i]);
    for (std::size_t i = 1; i < items.size(); i += 2) Verify(t, items[i]);
    for (std::size_t i = 1; i < items.size(); i += 2) Erase(t, items[i]);
    assert(t.Size() == 0);
    const Record zero{0, 0, 0, 777};
    Insert(t, zero);
    Verify(t, zero);
    Erase(t, zero);
    U64 set = 77, layout = 88;
    assert(!t.Erase(0, 0, set, layout) && set == 77 && layout == 88);
    // The two 64-bit hash halves are both required for equality.
    const Record a{55, 71, 90, 101}, b{55, 72, 91, 102};
    Insert(t, a); Insert(t, b); Erase(t, a); Verify(t, b); Erase(t, b);
    // Same-key insertion remains FIFO within a cluster in normal no-grow use.
    t.Insert(55, 71, 90, 101); t.Insert(55, 71, 91, 102);
    assert(t.Find(55, 71) == 101);
    assert(t.Erase(55, 71, set, layout) && set == 101 && layout == 90);
    assert(t.Find(55, 71) == 102);
    t.Clear();
    assert(t.Size() == 0 && t.SlotCount() == 16384);
}

static void RandomChurn() {
    Table t;
    Original orig;
    constexpr std::size_t live_count = 16000;
    std::vector<Record> live;
    for (std::size_t i = 1; i <= live_count; ++i) {
        live.push_back(Item(i, i % 127 == 0));
        Insert(t, live.back()); Insert(orig, live.back());
    }
    const auto initial_slots = t.SlotCount();
    assert(initial_slots >= 2 * live_count);
    std::mt19937_64 rng(905);
    for (U64 i = 1; i <= 300000; ++i) {
        const auto slot = std::size_t(rng() % live.size());
        Erase(t, live[slot]); Erase(orig, live[slot]);
        live[slot] = Item(live_count + i, i % 127 == 0);
        Insert(t, live[slot]); Insert(orig, live[slot]);
        Verify(t, live[slot]); Verify(orig, live[slot]);
        const auto& other = live[rng() % live.size()];
        Verify(t, other); Verify(orig, other);
        assert(t.Size() == live_count && t.SlotCount() == initial_slots);
        if (i % 1021 == 0) {
            for (const auto& record : live) { Verify(t, record); Verify(orig, record); }
        }
    }
    t.Clear(); orig.Clear();
    assert(t.Size() == 0 && orig.Size() == 0);
    for (const auto& record : live) assert(t.Find(record.key, record.check) == 0);
    std::cout << "PASS: 300000 churn operations, wrapped collisions, both hash halves, growth and clear\n";
}

static void ReverseIndex() {
    Table t;
    Native::KeptSetUsers users;
    struct Owned { Record r; std::array<U64, 7> handles; };
    std::unordered_map<U64, Owned> live;
    std::mt19937_64 rng(20261215);
    constexpr U64 skip = 999999;
    for (U64 i = 1; i <= 40000; ++i) {
        if (i % 3 != 0) {
            const auto r = Item(i, i % 97 == 0);
            U64 a = 1 + rng() % 257, b = 1 + rng() % 257;
            const std::array<U64, 7> handles{r.layout, a, b, a, 0, skip, b};
            Insert(t, r);
            users.Add(r.key, r.check, handles, skip);
            live.emplace(r.check, Owned{r, handles});
            Verify(t, r);
        } else {
            const U64 h = i % 27 == 0 ? 1000 + rng() % 16 : 1 + rng() % 257;
            std::vector<U64> expected, actual;
            for (const auto& [id, owned] : live) {
                if (std::find(owned.handles.begin(), owned.handles.end(), h) != owned.handles.end())
                    expected.push_back(id);
            }
            users.Drop(h, [&](U64 key, U64 check) {
                const auto it = live.find(check);
                assert(it != live.end() && it->second.r.key == key);
                Erase(t, it->second.r);
                actual.push_back(check);
                live.erase(it);
            });
            std::sort(expected.begin(), expected.end());
            std::sort(actual.begin(), actual.end());
            assert(expected == actual);
        }
        assert(t.Size() == live.size() && users.Kept() == live.size());
        if (i % 257 == 0) for (const auto& [id, owned] : live) {
            assert(id == owned.r.check);
            Verify(t, owned.r);
        }
    }
    t.Clear(); users.Clear();
    assert(t.Size() == 0 && users.Kept() == 0);
    std::cout << "PASS: 40000 reverse-index add/drop transitions, duplicate handles and handle reuse\n";
}

struct BenchResult { double ns; std::size_t slots, rebuilds; };
template<class T> static BenchResult Bench(std::size_t n, const std::vector<std::size_t>& positions) {
    T t;
    std::vector<Record> live;
    live.reserve(n);
    for (std::size_t i = 1; i <= n; ++i) {
        live.push_back(Item(i)); Insert(t, live.back());
    }
    [[maybe_unused]] const auto before_slots = t.SlotCount();
    [[maybe_unused]] std::size_t before_rebuilds = 0;
    if constexpr (requires { t.RebuildCount(); }) before_rebuilds = t.RebuildCount();
    std::vector<Record> next;
    next.reserve(positions.size());
    for (std::size_t i = 0; i < positions.size(); ++i) next.push_back(Item(n + i + 1));
    const auto start = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < positions.size(); ++i) {
        auto& r = live[positions[i]];
        Erase(t, r);
        r = next[i];
        Insert(t, r);
        Verify(t, r);
        Verify(t, live[(positions[i] + 59) % n]);
    }
    const auto end = std::chrono::steady_clock::now();
    std::size_t rebuilds = 0;
    if constexpr (requires { t.RebuildCount(); }) rebuilds = t.RebuildCount() - before_rebuilds;
    else assert(t.SlotCount() == before_slots);
    assert(t.Size() == n);
    return {std::chrono::duration<double, std::nano>(end - start).count() / positions.size(),
            t.SlotCount(), rebuilds};
}
static void Benchmark() {
    constexpr std::size_t operations = 300000;
    for (auto n : {4000u, 8000u, 64000u}) {
        std::mt19937_64 rng(905);
        std::vector<std::size_t> positions(operations);
        for (auto& p : positions) p = rng() % n;
        std::array<double, 5> a{}, b{};
        BenchResult original{}, optimized{};
        for (std::size_t i = 0; i < a.size(); ++i) {
            if (i % 2 == 0) {
                original = Bench<Original>(n, positions);
                optimized = Bench<Table>(n, positions);
            } else {
                optimized = Bench<Table>(n, positions);
                original = Bench<Original>(n, positions);
            }
            a[i] = original.ns; b[i] = optimized.ns;
        }
        std::sort(a.begin(), a.end()); std::sort(b.begin(), b.end());
        std::cout << "CHURN " << n << " live / " << operations << " cycles: "
                  << a[2] << " -> " << b[2] << " ns/cycle; rebuilds "
                  << original.rebuilds << " -> " << optimized.rebuilds
                  << "; slots " << original.slots << " -> " << optimized.slots << "\n";
    }
}
int main(int argc, char** argv) {
    WrapAndCollision();
    RandomChurn();
    ReverseIndex();
    if (argc > 1 && std::strcmp(argv[1], "--bench") == 0) Benchmark();
}
