// SPDX-License-Identifier: GPL-2.0-or-later
#include "ryty_gpu/native/region_refresh_read.h"
#include <cassert>
#include <chrono>
#include <iostream>
#include <random>
#include <string_view>
#include <vector>

using Address = std::uint64_t;
constexpr Address P = 4096;
struct Input {
    std::vector<Address> pages;
    std::vector<bool> selected, zero_on_fault, fault;
    Address end{};
};
struct ReadResult {
    bool ok{};
    std::size_t calls{}, retries{};
    std::vector<std::uint8_t> memory;
    std::vector<std::size_t> finished;
};
static auto GuestByte(Address address) {
    const auto x=address*0x9e3779b97f4a7c15ull;
    return static_cast<std::uint8_t>(x^(x>>21)^(x>>39));
}
static ReadResult Read(const Input& in,std::size_t max_pages,bool bulk_fault=false) {
    ReadResult out;
    out.memory.resize(in.pages.size()*P,0xCD);
    out.ok=Native::ReadRegionRefreshPages(std::span<const Address>{in.pages},in.end,max_pages,
        [&](std::size_t i){ return in.selected[i]; },
        [&](std::size_t i){ return in.zero_on_fault[i]; },
        [&](std::size_t i,Address addr,std::uint64_t bytes) {
            ++out.calls;
            assert(bytes>0 && addr==in.pages[i] && addr<in.end && bytes<=in.end-addr);
            assert(bytes<=max_pages*P && bytes<=out.memory.size()-i*P);
            const auto count=(bytes+P-1)/P;
            // Model a faulting platform memcpy which can write a prefix before
            // its exception. No partially read page is sent to the finish callback.
            for (std::uint64_t n=0;n<count;++n) {
                assert(i+n<in.pages.size() && in.pages[i+n]==addr+n*P && in.selected[i+n]);
                if (count>1) assert(!in.zero_on_fault[i+n]);
                if (in.fault[i+n] || (bulk_fault && count>1 && n==0)) {
                    std::fill_n(out.memory.data()+(i+n)*P,16,0xEF);
                    return false;
                }
                const auto len=std::min(P,bytes-n*P);
                for (std::uint64_t j=0;j<len;++j)
                    out.memory[(i+n)*P+j]=GuestByte(addr+n*P+j);
            }
            return true;
        },
        [&](std::size_t i,std::uint64_t bytes) {
            assert(in.zero_on_fault[i] && in.fault[i]);
            std::fill_n(out.memory.data()+i*P,bytes,0);
        },
        [&](std::size_t i,std::uint64_t bytes) {
            assert(in.selected[i] && bytes==std::min(P,in.end-in.pages[i]));
            assert(out.finished.empty()||out.finished.back()<i);
            for (std::uint64_t j=0;j<bytes;++j)
                assert(out.memory[i*P+j]==(in.fault[i]?0:GuestByte(in.pages[i]+j)));
            out.finished.push_back(i);
        },
        [&]{ ++out.retries; });
    return out;
}
static void CheckReads() {
    Input dense;
    dense.end=256*P;
    for (Address p=0;p<dense.end;p+=P) dense.pages.push_back(p);
    dense.selected.resize(256,true);
    dense.zero_on_fault.resize(256,false);
    dense.fault.resize(256,false);
    const auto old=Read(dense,1), batch=Read(dense,64);
    assert(old.ok&&batch.ok&&old.memory==batch.memory&&old.finished==batch.finished);
    assert(old.calls==256&&batch.calls==4);
    auto retry=Read(dense,64,true);
    assert(retry.ok&&retry.memory==old.memory&&retry.finished==old.finished&&retry.retries==4);
    dense.fault[15]=true;
    const auto bad=Read(dense,64);
    assert(!bad.ok&&bad.finished.size()==15&&bad.retries==1);
    dense.zero_on_fault[15]=true;
    const auto remapped=Read(dense,64);
    assert(remapped.ok&&remapped.finished.size()==256&&remapped.retries==0);
    std::mt19937 rng(912);
    for (unsigned trial=0;trial<512;++trial) {
        Input in;
        Address p=31*P;
        const auto n=1+rng()%64;
        for (unsigned i=0;i<n;++i) {
            in.pages.push_back(p);
            in.selected.push_back(rng()%5!=0);
            in.zero_on_fault.push_back(rng()%11==0);
            in.fault.push_back(in.selected.back()&&in.zero_on_fault.back()&&rng()%2==0);
            p+=(rng()%5==0?2:1)*P;
        }
        in.end=in.pages.back()+4*(1+rng()%(P/4));
        const auto a=Read(in,1),b=Read(in,64,trial%5==0);
        assert(a.ok&&b.ok&&a.finished==b.finished&&a.memory==b.memory);
    }
    Input top{{UINT64_MAX-4095,UINT64_MAX-8191},{true,true},{false,false},{false,false},UINT64_MAX};
    std::swap(top.pages[0],top.pages[1]);
    const auto a=Read(top,1),b=Read(top,64);
    assert(a.ok&&b.ok&&a.memory==b.memory&&b.calls==1);
    std::cout<<"guarded read: 256 contiguous pages per pass "<<old.calls<<" -> "<<batch.calls
             <<" calls; 512 randomized layouts, fault/zero/partial retries passed\n";
}

struct Run { std::uint64_t offset,bytes; friend bool operator==(const Run&,const Run&)=default; };
static std::vector<Run> Oracle(std::span<const std::uint8_t> a,std::span<const std::uint8_t> b) {
    std::vector<Run> result;
    for (std::size_t at=0;at<a.size();at+=16) {
        const auto n=std::min<std::size_t>(16,a.size()-at);
        if (std::equal(a.begin()+at,a.begin()+at+n,b.begin()+at)) continue;
        if (!result.empty()&&at-(result.back().offset+result.back().bytes)<64)
            result.back().bytes=at+n-result.back().offset;
        else result.push_back({at,n});
    }
    return result;
}
template<bool Skip>
static auto RunComparison(std::span<const std::uint8_t> a,std::span<const std::uint8_t> b) {
    std::vector<Run> result;
    const auto bytes=Native::VisitRegionRefreshChangedRuns<Skip>(a.data(),b.data(),a.size(),
        [&](auto offset,auto len){ result.push_back({offset,len}); });
    std::uint64_t total=0;
    for (auto r:result) total+=r.bytes;
    assert(total==bytes);
    return result;
}
static void CheckComparison() {
    std::mt19937 rng(912);
    for (unsigned trial=0;trial<8192;++trial) {
        const auto size=1+rng()%P;
        std::vector<std::uint8_t> before(size+3),now(size+3);
        for (auto& b:before) b=static_cast<std::uint8_t>(rng());
        now=before;
        // Include all-equal, dense, sparse, short final pieces and unaligned pointers.
        const auto mutations=trial%4==0?0:trial%4==1?1+rng()%8:trial%4==2?size:size/8;
        for (std::size_t n=0;n<mutations;++n) now[1+rng()%size]^=1+static_cast<std::uint8_t>(rng()%255);
        const std::span<const std::uint8_t> a{now.data()+1,size},b{before.data()+1,size};
        const auto expected=Oracle(a,b);
        assert(RunComparison<false>(a,b)==expected);
        assert(RunComparison<true>(a,b)==expected);
    }
    std::cout<<"dirty compare: 8192 randomized pages, both paths exactly match independent byte oracle\n";
}
template<bool Skip>
static std::pair<double,std::uint64_t> Measure(const std::vector<std::array<std::uint8_t,P>>& input,
                                             const std::vector<std::array<std::uint8_t,P>>& before) {
    std::uint64_t signature=0;
    const auto start=std::chrono::steady_clock::now();
    for (unsigned rep=0;rep<256;++rep) {
        for (std::size_t i=0;i<input.size();++i) {
            signature+=Native::VisitRegionRefreshChangedRuns<Skip>(input[i].data(),before[i].data(),P,
                [&](auto offset,auto bytes){ signature+=offset+bytes; });
        }
    }
    return {std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count(),signature};
}
static void Bench() {
    std::mt19937 rng(912);
    std::vector<std::array<std::uint8_t,P>> before(256),after;
    for(auto& page:before) for(auto& v:page) v=static_cast<std::uint8_t>(rng());
    for (unsigned mode=0;mode<3;++mode) {
        after=before;
        for (auto& page:after) {
            if (mode==0) page[rng()%P]^=1;
            if (mode==1) for(auto& x:page) x^=1;
        }
        const auto a=Measure<false>(after,before),b=Measure<true>(after,before);
        assert(a.second==b.second);
        std::cout<<(mode==0?"sparse":mode==1?"dense":"equal")
                 <<" comparison ms: legacy "<<a.first<<", block "<<b.first<<'\n';
    }
}
int main(int argc,char** argv) {
    CheckReads();
    CheckComparison();
    if (argc>1&&std::string_view(argv[1])=="--bench") Bench();
}
