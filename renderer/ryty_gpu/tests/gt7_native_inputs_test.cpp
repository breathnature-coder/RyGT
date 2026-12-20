// SPDX-License-Identifier: GPL-2.0-or-later
// PERF-GT7-930: exercise the production matcher with a minimal SSA instruction fixture.
#include "common/gt7_input_mode.h"
#include "shader_recompiler/gt7_native_inputs.h"
#include <array>
#include <cassert>
#include <cmath>
#include <random>

// PERF-GT7-931: exercise the production title gate without linking the runtime.
#if defined(RYTY_GPU) && defined(GT7_TEST_TITLE)
Common::GameTitle Common::CurrentGameTitle() {
    return LauncherGameTitle().value_or(GameTitle::GtSport);
}
#endif

namespace {
using namespace Shader::Gt7Inputs;
enum class Op { GetAttribute, FPSub32, FPFma32, Other };
enum class Attr { Param0, Param1, Param31 = 31, BaryCoordSmooth, BaryCoordSmoothSample, BaryCoordSmoothCentroid, BaryCoordNoPersp, Flat };
struct Node;
struct ArgValue {
    Node* node{};
    Attr attr{};
    unsigned num{};
    Node* TryInst() const { return node; }
    Attr Attribute() const { return attr; }
    unsigned U32() const { return num; }
};
struct Node {
    Op op{Op::GetAttribute};
    std::array<ArgValue, 3> args{};
    int uses{1};
    Op GetOpcode() const { return op; }
    int UseCount() const { return uses; }
    ArgValue Arg(unsigned index) const { return args.at(index); }
};
Node Read(Attr attr, unsigned channel, unsigned vertex = 0, int uses = 1) {
    Node n;
    n.args[0].attr = attr;
    n.args[1].num = channel;
    n.args[2].num = vertex;
    n.uses = uses;
    return n;
}
Node Expr(Op op, Node* a, Node* b, Node* c = nullptr) {
    Node n;
    n.op = op;
    n.args[0].node = a;
    n.args[1].node = b;
    n.args[2].node = c;
    return n;
}
struct Pair {
    Node a = Read(Attr::Param31, 3, 0, 2), b = Read(Attr::Param31, 3, 1);
    Node c = Read(Attr::Param31, 3, 2), d = Read(Attr::Param31, 3);
    Node i = Read(Attr::BaryCoordSmooth, 0), j = Read(Attr::BaryCoordSmooth, 1);
    Node x = Expr(Op::FPSub32, &b, &a), y = Expr(Op::FPSub32, &c, &d);
    Node p1 = Expr(Op::FPFma32, &x, &i, &a), p2 = Expr(Op::FPFma32, &y, &j, &p1);
};
} // namespace

int main(int argc, char** argv) {
    assert(argc == 2 && Common::Gt7NativeInputMode() == unsigned(argv[1][0] - '0'));
    assert(Common::Gt7NativeInputsRequested() == (argv[1][0] != '0'));
    assert(GuestInputs(0, true, true) == 0 && GuestInputs(33, false, true) == 0);
    assert(GuestInputs(32, true, true) == 31 && GuestInputs(32, true, false) == 0);
    assert(GuestInputs(32, false, false) == 32 && GuestInputs(1, true, true) == 0);
    Pair extra;
    extra.i.args[0].attr = extra.j.args[0].attr = Attr::BaryCoordSmoothCentroid;
    assert(Match(extra.p2) == Site::None && Match(extra.p2, true) == Site::Centroid);
    extra.i.args[0].attr = Attr::BaryCoordNoPersp;
    assert(Match(extra.p2, true) == Site::None);
    extra.j.args[0].attr = Attr::BaryCoordNoPersp;
    assert(Match(extra.p2) == Site::None && Match(extra.p2, true) == Site::LinearCentre);
    ++extra.d.uses;
    assert(Match(extra.p2, true) == Site::None);
    Coverage mixed_sites;
    mixed_sites.reads = 4;
    mixed_sites.Add(Site::Centroid);
    assert(mixed_sites.Eligible(false, true) && !mixed_sites.Eligible(false));
    mixed_sites.reads += 4;
    mixed_sites.Add(Site::Centre);
    assert(!mixed_sites.Eligible(true, true));
    BlockVector<int> vector, another;
    int count = 0;
    const auto emit = [&] { return ++count; };
    for (int channel = 0; channel < 4; ++channel) assert(vector.Get(7, emit) == 1);
    assert(another.Get(7, emit) == 2 && vector.Get(7, emit) == 1);
    assert(vector.Get(8, emit) == 3 && vector.Get(7, emit) == 4);
    assert(vector.Get(0, emit) == 5 && vector.Get(0, emit) == 6);
    Pair pair;
    assert(Match(pair.p2) == Site::Centre);
    pair.i.args[0].attr = pair.j.args[0].attr = Attr::BaryCoordSmoothSample;
    assert(Match(pair.p2) == Site::Sample0);
    auto reject = [](auto edit) {
        Pair p;
        edit(p);
        assert(Match(p.p2) == Site::None);
    };
    reject([](Pair& p) { ++p.a.uses; });
    reject([](Pair& p) { ++p.p1.uses; });
    reject([](Pair& p) { p.c.args[0].attr = Attr::Param1; });
    reject([](Pair& p) { p.b.args[2].num = 2; });
    reject([](Pair& p) { p.c.args[1].num = 2; });
    reject([](Pair& p) { p.j.args[0].attr = Attr::BaryCoordSmoothSample; });
    reject([](Pair& p) { p.i.args[0].attr = p.j.args[0].attr = Attr::Flat; });
    reject([](Pair& p) { p.i.op = Op::Other; });
    reject([](Pair& p) { p.p2.args[2].node = nullptr; });
    reject([](Pair& p) { p.x.args[1].node = &p.d; });
    reject([](Pair& p) { p.y.args[0].node = nullptr; });
    reject([](Pair& p) { p.j.args[1].num = 0; });
    Coverage c;
    assert(!c.Eligible(true));
    c.reads = 4;
    c.Add(Site::Sample0);
    assert(c.Eligible(true) && !c.Eligible(false));
    ++c.reads; // a raw MOV on another channel
    assert(!c.Eligible(true));
    c.reads = 8;
    c.Add(Site::Centre);
    assert(!c.Eligible(true));
    Coverage mixed;
    mixed.reads = 8;
    mixed.Add(Site::Centre);
    mixed.Add(Site::Centre);
    assert(mixed.Eligible(false));
    mixed.reject = true;
    assert(!mixed.Eligible(true));

    // Compare the source expression to its mathematical form on smooth,
    // perspective-correct weights, including extrapolation around triangle edges.
    std::mt19937 gen(930);
    std::uniform_real_distribution<float> values(-1.f, 1.f);
    for (int n = 0; n < 100000; ++n) {
        const auto a = values(gen), b = values(gen), d = values(gen);
        const auto i = values(gen), j = values(gen);
        const double ref = (1.0 - i - j) * a + double(i) * b + double(j) * d;
        const float fma = std::fma(d - a, j, std::fma(b - a, i, a));
        assert(std::abs(fma - ref) < 1.e-6);
    }
}
