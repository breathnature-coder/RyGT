// SPDX-License-Identifier: GPL-2.0-or-later
// PERF-GT7-930: recognise a complete perspective interpolation in the final SSA graph.
// The transformation must cover an entire input location, not just one channel.
#pragma once

#include <cstdint>

namespace Shader::Gt7Inputs {

// PERF-GT7-931: do not collapse different interpolation sites or qualifiers.
enum class Site { None, Centre, Sample0, Centroid, LinearCentre };

// The emitter sometimes splits a single IR block into multiple SPIR-V labels.
// Limit reuse to the exact defining label, never a predecessor or sibling.
template <typename Id>
struct BlockVector {
    std::uint32_t label{};
    Id value{};

    template <class Emit>
    Id Get(std::uint32_t current, Emit emit) {
        if (!current) return emit();
        if (label != current) {
            value = emit();
            label = current;
        }
        return value;
    }
};

// The synthetic clip-distance input is appended to the fragment input list
// and belongs to the clip test. It must never be considered a guest varying.
constexpr unsigned GuestInputs(unsigned count, bool clip, bool extended) {
    if (count > 32 || !count || (clip && !extended)) return 0;
    return count - unsigned(clip);
}

struct Coverage {
    unsigned reads{};
    unsigned covered{};
    Site site{};
    bool reject{};

    void Add(Site next) {
        reject |= site != Site::None && site != next;
        site = next;
        covered += 4; // P0, P1 and a distinct P0, P2 in the translator
    }

    bool Eligible(bool sample0, bool extended = false) const {
        return !reject && reads != 0 && reads == covered &&
               (site == Site::Centre || (site == Site::Sample0 && sample0) ||
                (extended && (site == Site::Centroid || site == Site::LinearCentre)));
    }
};

// Inst exposes the shader IR's read-only instruction interface. Keeping this
// recognizer independent from the emitter allows negative tests on host builds.
template <typename Inst>
Site Match(const Inst& root, bool extended = false) {
    using Op = decltype(root.GetOpcode());
    using Attr = decltype(root.Arg(0).Attribute());
    if (root.GetOpcode() != Op::FPFma32) return Site::None;
    auto* first = root.Arg(2).TryInst();
    auto* dy = root.Arg(0).TryInst();
    auto* j = root.Arg(1).TryInst();
    if (!first || first->GetOpcode() != Op::FPFma32 || first->UseCount() != 1 ||
        !dy || dy->GetOpcode() != Op::FPSub32 || dy->UseCount() != 1 ||
        !j || j->GetOpcode() != Op::GetAttribute) return Site::None;
    auto* dx = first->Arg(0).TryInst();
    auto* i = first->Arg(1).TryInst();
    if (!dx || dx->GetOpcode() != Op::FPSub32 || dx->UseCount() != 1 ||
        !i || i->GetOpcode() != Op::GetAttribute ||
        i->Arg(0).Attribute() != j->Arg(0).Attribute() ||
        i->Arg(1).U32() != 0 || j->Arg(1).U32() != 1 ||
        i->Arg(2).U32() || j->Arg(2).U32()) return Site::None;
    const auto coord = i->Arg(0).Attribute();
    Site site = Site::None;
    if (coord == Attr::BaryCoordSmooth) site = Site::Centre;
    if (coord == Attr::BaryCoordSmoothSample) site = Site::Sample0;
    if (extended && coord == Attr::BaryCoordSmoothCentroid) site = Site::Centroid;
    if (extended && coord == Attr::BaryCoordNoPersp) site = Site::LinearCentre;
    if (site == Site::None) return site;
    auto* base = first->Arg(2).TryInst();
    if (!base || base->GetOpcode() != Op::GetAttribute || dx->Arg(1).TryInst() != base) {
        return Site::None;
    }
    const auto attr = base->Arg(0).Attribute();
    const auto chan = base->Arg(1).U32();
    if (attr < Attr::Param0 || attr > Attr::Param31 || chan > 3) return Site::None;
    const auto read = [&](const Inst* inst, unsigned vertex, int uses) {
        return inst && inst->GetOpcode() == Op::GetAttribute && inst->UseCount() == uses &&
               inst->Arg(0).Attribute() == attr && inst->Arg(1).U32() == chan &&
               inst->Arg(2).U32() == vertex;
    };
    // fma(P2-P0, J, fma(P1-P0, I, P0)). Reject any extra consumer or modified weight.
    if (!read(base, 0, 2) || !read(dx->Arg(0).TryInst(), 1, 1) ||
        !read(dy->Arg(0).TryInst(), 2, 1) || !read(dy->Arg(1).TryInst(), 0, 1)) {
        return Site::None;
    }
    return site;
}
} // namespace Shader::Gt7Inputs
