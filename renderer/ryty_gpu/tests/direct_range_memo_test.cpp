// SPDX-License-Identifier: GPL-2.0-or-later
// PERF-SGT-901: compare the indexed memo to the original disjoint view map.
#include "ryty_gpu/native/epoch_lookup_memo.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <string_view>
#include <utility>

using U64 = std::uint64_t;
using Result = std::optional<std::pair<U64, U64>>;
struct View { U64 end, handle; };

struct Model {
    std::map<U64, View> views;
    std::mutex mutex;
    U64 epoch = 1;
    Result Exact(U64 address, U64 size) const {
        auto it = views.upper_bound(address);
        if (it == views.begin()) return {};
        --it;
        if (address > it->second.end || size > it->second.end - address) return {};
        return std::pair{it->second.handle, address - it->first};
    }
};
struct Memo {
    Native::EpochRangeMemo<U64> recent;
    Native::EpochRangeBucketMemo<U64> older;
};

template<bool Multi>
Result Find(Model& m, Memo& memo, U64 address, U64 size, U64& walks, bool recent = true) {
    if (recent) {
        if (auto hit = memo.recent.Find(&m,m.epoch,address,size))
            return std::pair{hit->value,hit->offset};
    }
    std::scoped_lock lk{m.mutex};
    if (auto hit = memo.recent.Find(&m,m.epoch,address,size))
        return std::pair{hit->value,hit->offset};
    if constexpr (Multi) {
        if (auto hit = memo.older.Find(&m,m.epoch,address,size)) {
            memo.recent.Store(&m,m.epoch,hit->begin,hit->end,hit->value);
            return std::pair{hit->value,address-hit->begin};
        }
    }
    ++walks;
    auto it = m.views.upper_bound(address);
    if (it == m.views.begin()) return {};
    --it;
    const auto& [begin, view] = *it;
    if (address > view.end || size > view.end-address) return {};
    if (address < view.end) {
        memo.recent.Store(&m,m.epoch,begin,view.end,view.handle);
        if constexpr (Multi) memo.older.Store(&m,m.epoch,address,begin,view.end,view.handle);
    }
    return std::pair{view.handle,address-begin};
}
void Fill(Model& m) {
    for (U64 i=0; i<256; ++i)
        m.views.emplace(i*65536+1024, View{i*65536+48128, i+1});
    m.views.emplace(48128,View{65536,257});
    m.views.emplace(std::numeric_limits<U64>::max()-1024,
                    View{std::numeric_limits<U64>::max(),258});
}
U64 WorkAddress(U64 i,unsigned active) {
    return ((i%active)*31%256)*65536+1024+(i%128);
}
template<bool Multi>
U64 HotSequence(unsigned active,U64 n,bool recent=true) {
    Model m; Fill(m);
    Memo memo;
    U64 walks=0;
    for(U64 i=0;i<n;++i) {
        const U64 address=WorkAddress(i,active);
        assert(Find<Multi>(m,memo,address,64,walks,recent)==m.Exact(address,64));
    }
    return walks;
}
template<bool Multi>
double Bench(unsigned active) {
    Model m; Fill(m);
    Memo memo;
    U64 walks=0,sum=0;
    constexpr U64 n=4000000;
    const auto begin=std::chrono::steady_clock::now();
    for(U64 i=0;i<n;++i) {
        auto hit=Find<Multi>(m,memo,WorkAddress(i,active),64,walks);
        sum+=hit->first+hit->second;
    }
    const auto elapsed=std::chrono::duration<double,std::nano>(
        std::chrono::steady_clock::now()-begin).count()/n;
    std::printf("%s active=%u: %.2f ns/lookup, walks=%llu checksum=%llu\n",
        Multi?"indexed":"baseline",active,elapsed,
        static_cast<unsigned long long>(walks),static_cast<unsigned long long>(sum));
    return elapsed;
}
int main(int argc,char** argv) {
    if(argc==2 && std::string_view(argv[1])=="--bench") {
        for(unsigned a : {1,4,8,32,128}) {
            std::array<double,5> baseline{},indexed{};
            for(std::size_t i=0;i<baseline.size();++i) {
                baseline[i]=Bench<false>(a);
                indexed[i]=Bench<true>(a);
            }
            std::sort(baseline.begin(),baseline.end());
            std::sort(indexed.begin(),indexed.end());
            std::printf("MEDIAN active=%u baseline=%.2f indexed=%.2f ns\n",a,baseline[2],indexed[2]);
        }
        return 0;
    }
    assert(HotSequence<false>(4,10000)==10000);
    assert(HotSequence<true>(4,10000)==4);
    assert(HotSequence<true>(4,10000,false)==4);
    assert(HotSequence<true>(1,10000)==1);
    Memo memo;
    Model a,b;
    Fill(a); Fill(b);
    U64 walks=0;
    b.views[1024].handle=1000;
    const auto check=[&](Model& m,U64 addr,U64 size) {
        assert(Find<true>(m,memo,addr,size,walks)==m.Exact(addr,size));
    };
    check(a,1024,47104);
    check(a,48128,0);
    check(a,48128,17408);
    check(a,65536,0);
    check(a,65536,1);
    check(a,1023,1);
    check(a,std::numeric_limits<U64>::max()-1024,1024);
    check(a,std::numeric_limits<U64>::max()-2,3);
    check(a,1024,std::numeric_limits<U64>::max());
    check(b,1024,1);
    check(a,1024,1);
    ++a.epoch;
    a.views.erase(1024);
    check(a,1024,1);
    ++a.epoch;
    a.views.emplace(1024,View{2048,9999});
    check(a,1024,1);
    check(a,2047,2);
    // Exercise collisions, generation changes, owner switching, gaps and
    // oversized requests against the original upper_bound implementation.
    U64 rng=0x4cae17;
    for (unsigned i=0;i<500000;++i) {
        rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
        auto& m=(rng&1)?a:b;
        U64 addr=(rng>>8)%(256*65536);
        U64 size=(rng>>32)%65537;
        if (i%97==0) ++m.epoch;
        check(m,addr,size);
    }
    std::puts("PASS: 500,000 oracle comparisons, mapping generations, owner changes, boundaries");
    std::puts("PASS: alternating four views: map walks 10000 -> 4; rollback 10000 walks");
    return 0;
}
