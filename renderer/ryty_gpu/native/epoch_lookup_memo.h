// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
namespace Native {
// Non-owning thread-local lookups. Owners invalidate their epoch before deleting
// or replacing resources. Range users keep the original owner lock held.
template<class Value, std::size_t Capacity=16> class EpochValueMemo {
    struct Entry { const void* owner{}; std::uint64_t epoch{},key{}; Value value{}; };
    std::array<Entry,Capacity> entries{};
public:
    std::optional<Value> Find(const void* owner,std::uint64_t epoch,std::uint64_t key) const {
        const auto& entry=entries[key%Capacity];
        if(entry.owner==owner&&entry.epoch==epoch&&entry.key==key)return entry.value;
        return {};
    }
    void Store(const void* owner,std::uint64_t epoch,std::uint64_t key,Value value) {
        entries[key%Capacity]={owner,epoch,key,value};
    }
};
template<class Value> class EpochRangeMemo {
    const void* owner{};
    std::uint64_t epoch{},begin{},end{};
    Value value{};
public:
    struct Hit { Value value; std::uint64_t offset; };
    std::optional<Hit> Find(const void* who,std::uint64_t version,
                            std::uint64_t address,std::uint64_t size) const {
        // A zero-size lookup at end can select an adjacent view in the map.
        // Let the ordinary lookup decide that boundary case.
        if(owner==who&&epoch==version&&address>=begin&&address<end&&size<=end-address)
            return Hit{value,address-begin};
        return {};
    }
    void Store(const void* who,std::uint64_t version,std::uint64_t first,
               std::uint64_t last,Value result) {
        owner=who;epoch=version;begin=first;end=last;value=result;
    }
};
// PERF-SGT-901: one bounded, indexed probe for older imported views under
// the owning map's mutex. Bucket collisions are ordinary misses; the full
// owner, epoch and exclusive range must still match before reusing a view.
template<class Value, std::size_t Capacity=64> class EpochRangeBucketMemo {
    static_assert(Capacity > 0 && (Capacity & (Capacity - 1)) == 0);
    struct Range {
        const void* owner{};
        std::uint64_t epoch{}, begin{}, end{};
        Value value{};
    };
    std::array<Range, Capacity> entries{};
    static std::size_t Index(std::uint64_t address) {
        // Mix 16 KiB guest-page numbers, so aligned mapped views do not all
        // collide in the low bits. A view may occupy more than one bucket.
        const auto page=address>>14;
        return (page ^ (page>>7) ^ (page>>19)) & (Capacity-1);
    }
public:
    struct Hit { Value value; std::uint64_t begin, end; };
    std::optional<Hit> Find(const void* owner,std::uint64_t epoch,
                            std::uint64_t address,std::uint64_t size) const {
        const auto& entry=entries[Index(address)];
        if(entry.owner==owner && entry.epoch==epoch && address>=entry.begin &&
           address<entry.end && size<=entry.end-address)
            return Hit{entry.value,entry.begin,entry.end};
        return {};
    }
    void Store(const void* owner,std::uint64_t epoch,std::uint64_t address,
               std::uint64_t begin,std::uint64_t end,Value value) {
        entries[Index(address)]={owner,epoch,begin,end,value};
    }
};
}
