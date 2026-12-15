// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Native {
// PERF-GTS-376: the descriptor sets kept across command lists, found by the two halves of a
// 128-bit hash of their key. One array, linear probing.
// PERF-SGT-905: close the probe chain on deletion instead of accumulating tombstones.
// At <=43.75% live load, ordinary XXH3 keys form short clusters. Churn no longer triggers a
// whole-table rebuild under the descriptor cache lock; grow only for additional live sets.
// Caller retains the same lock, set publication and GPU-tick retirement protocol.
template <class Set>
class KeptSetTable {
    struct Slot {
        std::uint64_t key = 0, check = 0, layout = 0;
        Set set{};
        bool occupied = false;
    };
    std::vector<Slot> slots;
    std::size_t count = 0;

    void Rebuild(std::size_t capacity) {
        std::vector<Slot> old(capacity);
        old.swap(slots);
        count = 0;
        for (const auto& slot : old) {
            if (slot.occupied) Insert(slot.key, slot.check, slot.layout, slot.set);
        }
    }

public:
    KeptSetTable() : slots(std::size_t{1} << 14) {}

    Set Find(std::uint64_t key, std::uint64_t check) const {
        const std::size_t mask = slots.size() - 1;
        for (std::size_t i = key & mask;; i = (i + 1) & mask) {
            const auto& slot = slots[i];
            if (!slot.occupied) return {};
            if (slot.key == key && slot.check == check) return slot.set;
        }
    }

    void Insert(std::uint64_t key, std::uint64_t check, std::uint64_t layout, Set set) {
        // PERF-SGT-906: leave extra headroom for a locally repaired probe chain.\n        // The initial 50% candidate was slightly slower at 8,000 live entries.\n        // 7/16 avoids that near-half-full case without growing past the former\n        // table's churn-expanded capacity in the measured workloads.\n        if (count + 1 > slots.size() / 2 - slots.size() / 16) {
            Rebuild(slots.size() * 2);
        }
        const std::size_t mask = slots.size() - 1;
        std::size_t i = key & mask;
        while (slots[i].occupied) i = (i + 1) & mask;
        slots[i] = {key, check, layout, set, true};
        ++count;
    }

    /// Takes the entry out; false when there is none.
    bool Erase(std::uint64_t key, std::uint64_t check, Set& set, std::uint64_t& layout) {
        const std::size_t mask = slots.size() - 1;
        for (std::size_t i = key & mask;; i = (i + 1) & mask) {
            const auto& slot = slots[i];
            if (!slot.occupied) return false;
            if (slot.key != key || slot.check != check) continue;
            set = slot.set;
            layout = slot.layout;
            --count;
            // Move a following entry only if the hole is on its circular
            // probe path (including clusters that wrap at the end).
            // Each moved entry creates the next hole; the final empty slot
            // ends the scan. Lookups still stop at the first empty slot.
            std::size_t hole = i;
            for (std::size_t j = (i + 1) & mask; slots[j].occupied; j = (j + 1) & mask) {
                const std::size_t home = slots[j].key & mask;
                if (((hole - home) & mask) < ((j - home) & mask)) {
                    slots[hole] = slots[j];
                    hole = j;
                }
            }
            slots[hole].occupied = false;
            slots[hole].set = Set{};
            return true;
        }
    }

    std::size_t Size() const {
        return count;
    }

    /// Table size, for churn regression tests (not used on the renderer hot path).
    std::size_t SlotCount() const {
        return slots.size();
    }

    void Clear() {
        slots.assign(std::size_t{1} << 14, Slot{});
        count = 0;
    }
};
} // namespace Native
