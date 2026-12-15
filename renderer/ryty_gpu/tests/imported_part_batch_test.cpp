// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/buffer_cache/imported_part_plan.h"
#include <cassert>
#include <iostream>
#include <map>
#include <memory>
#include <random>

using VideoCore::ImportedPartRequest;
using VideoCore::ImportedPartBatch;
using VideoCore::AppendImportedPartBatch;
constexpr std::uint64_t P = 4096;

struct View {
    std::uint64_t begin, end;
    std::shared_ptr<int> wrapper, lease;
};
struct Part {
    std::uint64_t view_begin, offset, range_offset, size;
    std::shared_ptr<int> lease;
    friend bool operator==(const Part&, const Part&) = default;
};
struct CountingMap : std::map<std::uint64_t, View> {
    mutable std::size_t walks{};
    auto upper_bound(std::uint64_t address) const {
        ++walks;
        return std::map<std::uint64_t, View>::upper_bound(address);
    }
};
static const auto Make = [](const View& view, std::uint64_t offset,
                            std::uint64_t range_offset, std::uint64_t bytes) {
    return Part{view.begin, offset, range_offset, bytes, view.lease};
};
static void Add(CountingMap& views, std::uint64_t begin, std::uint64_t end) {
    views.emplace(begin, View{begin, end, std::make_shared<int>(1), std::make_shared<int>(2)});
}
static auto Legacy(const CountingMap& views, ImportedPartRequest request,
                   std::uint64_t align=4, std::uint64_t size_align=4) {
    return VideoCore::PlanImportedParts<Part>(views, request.address, request.size, align, size_align, Make);
}
static bool Batch(const CountingMap& views, std::span<const ImportedPartRequest> requests,
                  ImportedPartBatch<Part>& result, std::uint64_t align=4, std::uint64_t size_align=4) {
    return AppendImportedPartBatch(views, requests, align, size_align, result, Make);
}

static void RepresentativeRefresh() {
    CountingMap views;
    Add(views, 0, 256 * P);
    std::vector<ImportedPartRequest> requests;
    for (std::uint64_t page=0; page<256; ++page) {
        requests.push_back({page*P, P, false}); // CPU snapshot, validate only
        if (page % 8 == 0) requests.push_back({page*P + 128, 256, true}); // GPU overlay
    }
    std::size_t old_parts = 0;
    for (const auto request : requests) {
        const auto old = Legacy(views, request);
        assert(old);
        old_parts += old->size();
    }
    const auto old_walks = views.walks;
    views.walks = 0;
    const auto initial_refs = views.begin()->second.lease.use_count();
    ImportedPartBatch<Part> result;
    for (size_t i = 0; i < requests.size();) {
        const auto count = std::min<std::size_t>(256, requests.size() - i);
        assert(Batch(views, std::span<const ImportedPartRequest>{requests}.subspan(i, count), result));
        i += count;
    }
    assert(result.slices.size() == requests.size());
    assert(old_walks == 288 && old_parts == 288);
    assert(views.walks == 2 && result.parts.size() == 32);
    assert(views.begin()->second.lease.use_count() == initial_refs + 32);
    for (size_t i=0; i<requests.size(); ++i) {
        const auto span = result.Get(i);
        if (requests[i].retain) {
            assert(span.size() == 1 && span[0].range_offset == 0);
            assert(span[0].offset == requests[i].address && span[0].size == requests[i].size);
        } else assert(span.empty());
    }
    // GPU-source ownership survives removing the original imported view, and
    // validation-only requests do not secretly hold more resource owners.
    std::weak_ptr<int> lease = views.begin()->second.lease;
    views.clear();
    assert(!lease.expired());
    result.parts.clear();
    assert(lease.expired());
    std::cout << "288 requests: map walks " << old_walks << " -> 2; leased parts "
              << old_parts << " -> 32\n";
}

static void CheckFailures() {
    CountingMap views;
    Add(views, 0, P);
    Add(views, P, 2*P);
    Add(views, 3*P, 4*P);
    ImportedPartBatch<Part> result;
    const ImportedPartRequest good[]{{P-16,32,true},{P,16,false}};
    assert(Batch(views, good, result));
    assert(result.parts.size()==2 && result.Get(0)[1].range_offset==16 && result.Get(1).empty());
    const auto first_parts=result.parts;
    const auto first_slices=result.slices.size();
    const ImportedPartRequest hole[]{{0,16,true},{P,3*P,false}};
    assert(!Batch(views, hole, result));
    assert(result.parts==first_parts && result.slices.size()==first_slices);
    const ImportedPartRequest wrong[]{{1,16,false}};
    assert(!Batch(views, wrong, result));
    const ImportedPartRequest unaligned_size[]{{0,15,true}};
    assert(!Batch(views, unaligned_size,result));
    const ImportedPartRequest overflow[]{{UINT64_MAX-3,8,true}};
    assert(!Batch(views,overflow,result));
    const ImportedPartRequest zero[]{{0,0,false}};
    assert(!Batch(views,zero,result));
    views.find(P)->second.lease.reset();
    const ImportedPartRequest unowned[]{{P,16,false}};
    assert(!Batch(views,unowned,result)); // validate-only checks the same invariants
    views.find(0)->second.wrapper.reset();
    const ImportedPartRequest unwrapped[]{{0,16,false}};
    assert(!Batch(views,unwrapped,result));
    assert(result.parts==first_parts && result.slices.size()==first_slices);
    assert(!Batch(views,good,result,0,4));
}

static void Randomized() {
    std::mt19937 random(910);
    std::size_t queries=0, accepted=0;
    for (unsigned trial=0; trial<2048; ++trial) {
        CountingMap views;
        for (std::uint64_t page=0; page<64;) {
            const auto n=std::min<std::uint64_t>(1+random()%7,64-page);
            if (random()%5 != 0) Add(views,page*P,(page+n)*P);
            page+=n;
        }
        for (unsigned group=0;group<16;++group) {
            ImportedPartBatch<Part> batch;
            std::vector<ImportedPartRequest> requests;
            std::vector<std::vector<Part>> expected;
            bool valid=true;
            for (unsigned i=0, n=1+random()%8; i<n;++i) {
                const std::uint64_t address=4*(random()%(64*P/4));
                const std::uint64_t size=4*(1+random()%(3*P/4));
                const ImportedPartRequest req{address,size,random()%2!=0};
                requests.push_back(req);
                const auto old=Legacy(views,req);
                ++queries;
                if (!old) valid=false;
                expected.push_back(req.retain&&old ? *old : std::vector<Part>{});
            }
            assert(Batch(views,requests,batch)==valid);
            if (!valid) {
                assert(batch.slices.empty()&&batch.parts.empty());
                continue;
            }
            ++accepted;
            assert(batch.slices.size()==requests.size());
            for (std::size_t k=0;k<requests.size();++k) {
                const auto got=batch.Get(k);
                assert(got.size()==expected[k].size());
                assert(std::equal(got.begin(),got.end(),expected[k].begin()));
            }
        }
    }
    assert(accepted>0);
    std::cout << queries << " requests compared against per-range oracle; "
              << accepted << " successful batches, failed batches atomic\n";
}
int main() {
    RepresentativeRefresh();
    CheckFailures();
    Randomized();
}
