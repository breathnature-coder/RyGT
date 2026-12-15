// SPDX-License-Identifier: GPL-2.0-or-later
#include "ryty_gpu/native/region_refresh_upload.h"
#include <cassert>
#include <cstring>
#include <iostream>
#include <random>
#include <vector>

constexpr std::uint64_t P = 4096, Chunk = 1ull << 20;
struct Slot {
    std::size_t chunk{};
    std::uint64_t offset{}, bytes{};
    friend bool operator==(const Slot&, const Slot&) = default;
};
struct Allocator {
    std::size_t chunk{}, calls{}, retries{};
    std::uint64_t used{}, capacity{Chunk};
    std::uint64_t Tail() const {
        const auto offset=(used+15)&~std::uint64_t{15};
        return offset<=capacity ? capacity-offset : 0;
    }
    Slot Allocate(std::uint64_t bytes) {
        ++calls;
        assert(bytes && bytes <= capacity);
        if (Tail()<bytes) { ++chunk; used=0; }
        const auto offset=(used+15)&~std::uint64_t{15};
        used=offset+bytes;
        return {chunk,offset,bytes};
    }
};
static auto Legacy(const std::vector<std::uint64_t>& sizes, Allocator& alloc) {
    std::vector<Slot> slots(sizes.size());
    for (std::size_t i=0;i<sizes.size();++i) if (sizes[i]) slots[i]=alloc.Allocate(sizes[i]);
    return slots;
}
static auto Batched(const std::vector<std::uint64_t>& sizes, Allocator& alloc, bool force_retry) {
    std::vector<Slot> slots(sizes.size());
    const auto size=[&](std::size_t i){ return sizes[i]; };
    for (std::size_t i=0;i<sizes.size();) {
        if (!size(i)) { ++i; continue; }
        const auto limit=alloc.Tail()>=size(i)?std::min(Chunk,alloc.Tail()):Chunk;
        const auto group=Native::PlanRegionRefreshUploadGroup(i,sizes.size(),limit,size);
        assert(group.pages && group.first==i && group.end>i && group.bytes<=limit);
        const bool fail=force_retry && group.pages>1 && (alloc.calls%3==0);
        if (group.pages==1 || fail) {
            if (fail) { ++alloc.calls; ++alloc.retries; }
            for (std::size_t j=group.first;j<group.end;++j)
                if (size(j)) slots[j]=alloc.Allocate(size(j));
        } else {
            const auto allocation=alloc.Allocate(group.bytes);
            Native::VisitRegionRefreshUploadGroup(group,size,[&](std::size_t page,auto offset,auto bytes) {
                assert(offset%16==0 && offset+bytes<=allocation.bytes);
                slots[page]={allocation.chunk,allocation.offset+offset,bytes};
            });
        }
        i=group.end;
    }
    return slots;
}
static void TestAllocation() {
    std::vector<std::uint64_t> dense(256,P);
    Allocator legacy{},batch{};
    assert(Legacy(dense,legacy)==Batched(dense,batch,false));
    assert(legacy.calls==256 && batch.calls==1);
    std::mt19937 random(911);
    std::size_t legacy_total=0, batch_total=0;
    for (int trial=0;trial<2048;++trial) {
        std::vector<std::uint64_t> sizes(1+random()%1024);
        for (auto& size:sizes) {
            switch(random()%5) {
            case 0: size=0; break;
            case 1: size=4*(1+random()%(P/4)); break;
            default: size=P; break;
            }
        }
        Allocator old{},fresh{},retry{};
        old.used=fresh.used=retry.used=random()%(Chunk+1);
        const auto expected=Legacy(sizes,old);
        assert(expected==Batched(sizes,fresh,false));
        assert(expected==Batched(sizes,retry,true));
        assert(old.used==fresh.used && old.chunk==fresh.chunk);
        assert(old.used==retry.used && old.chunk==retry.chunk);
        legacy_total+=old.calls;batch_total+=fresh.calls;
    }
    std::cout<<"upload allocation: 256 contiguous pages "<<legacy.calls<<" -> "<<batch.calls
             <<"; 2048 randomized plans "<<legacy_total<<" -> "<<batch_total<<" reservations\n";
}
struct Run { std::uint64_t offset,bytes; };
static auto TestStage(std::uint64_t page_bytes,const std::vector<Run>& runs,std::mt19937& random) {
    // Existing GPU data is different from guest data; only logical copy
    // spans may overwrite it, including after an overlay.
    std::vector<std::uint8_t> snapshot(page_bytes), sparse(page_bytes,0xCD),
        old_gpu(page_bytes), new_gpu(page_bytes);
    for (std::size_t i=0;i<page_bytes;++i) {
        snapshot[i]=static_cast<std::uint8_t>(random());
        old_gpu[i]=new_gpu[i]=static_cast<std::uint8_t>(random());
    }
    std::uint64_t staged=0;
    for (const auto run:runs) {
        const auto span=Native::RegionRefreshStageRange(page_bytes,run.offset,run.bytes);
        assert(span.bytes && span.offset<=run.offset &&
               span.offset+span.bytes>=run.offset+run.bytes &&
               span.offset+span.bytes<=page_bytes);
        // Padding is written in the CPU upload allocation, never to the
        // GPU region. Compare the exact original GPU destination spans.
        std::memcpy(sparse.data()+span.offset,snapshot.data()+span.offset,span.bytes);
        staged+=span.bytes;
        std::memcpy(old_gpu.data()+run.offset,snapshot.data()+run.offset,run.bytes);
        std::memcpy(new_gpu.data()+run.offset,sparse.data()+run.offset,run.bytes);
    }
    assert(old_gpu==new_gpu);
    return staged;
}
static void TestStaging() {
    std::mt19937 random(911);
    std::uint64_t sparse_bytes=0;
    for (unsigned page=0;page<256;++page) sparse_bytes+=TestStage(P,{{128,16}},random);
    assert(sparse_bytes==16*1024);
    assert(TestStage(P,{},random)==0);
    assert(TestStage(P,{{0,P}},random)==P);
    assert(TestStage(68,{{64,4}},random)==4);
    assert(Native::RegionRefreshStageRange(P,0,0).bytes==0);
    assert(Native::RegionRefreshStageRange(P,P-4,8).bytes==0);
    assert(Native::RegionRefreshStageRange(P,UINT64_MAX,4).bytes==0);
    assert(Native::RegionRefreshStageRange(P+1,0,4).bytes==0);
    for (unsigned trial=0;trial<4096;++trial) {
        const auto size=4*(1+random()%(P/4));
        std::vector<Run> runs;
        for (std::uint64_t at=0;at<size;) {
            // Pairwise disjoint spans with >=64-byte gap, as the renderer's
            // comparison joins runs separated by shorter gaps.
            at+=16*(1+random()%12);
            if (at>=size) break;
            const auto n=std::min<std::uint64_t>(16*(1+random()%32),size-at);
            runs.push_back({at,n});
            at+=n+64;
        }
        assert(TestStage(size,runs,random)<=size);
    }
    std::cout<<"staging: 256 pages, 16 changed bytes each: "<<256*P<<" -> "<<sparse_bytes
             <<" mapped bytes; 4096 byte-exact randomized pages\n";
}
int main() { TestAllocation();TestStaging(); }
