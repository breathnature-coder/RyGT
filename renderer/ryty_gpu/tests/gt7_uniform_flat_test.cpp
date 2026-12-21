// SPDX-License-Identifier: GPL-2.0-or-later
// PERF-GT7-938: exact admission and byte-for-byte std140 mapping.
#include "common/gt7_input_mode.h"
#include "shader_recompiler/gt7_uniform_flat.h"
#include <cassert>
#include <cstring>
#include <vector>
#ifdef RYTY_GPU
Common::GameTitle Common::CurrentGameTitle() {
    return LauncherGameTitle().value_or(GameTitle::GtSport);
}
#endif
int main(int argc, char** argv) {
    using namespace Shader::Gt7UniformFlat;
    assert(argc == 2 && Common::Gt7UniformFlatRequested() == (argv[1][0] == '1'));
    auto check = [](auto hash, bool vertex, bool fragment) {
        for (unsigned mask = 0; mask < 16; ++mask) {
            const bool request = mask & 1, v = mask & 2, f = mask & 4, dma = mask & 8;
            assert(Eligible(request, v, f, dma, hash, 220) ==
                   (request && !dma && v == vertex && f == fragment));
        }
        assert(!Eligible(true, vertex, fragment, false, hash | (1ull << 48), 220));
        assert(!Eligible(true, vertex, fragment, false, hash, 15));
        assert(!Eligible(true, vertex, fragment, false, hash, MaxWords + 1));
        assert(Eligible(true, vertex, fragment, false, hash, 16));
        assert(Eligible(true, vertex, fragment, false, hash, MaxWords));
    };
    for (auto hash : Vertex) check(hash, true, false);
    for (auto hash : Fragment) check(hash, false, true);
    assert(!Matches(0x4ac3a84b, false, true));
    assert(!Matches(0x7df429fc, false, true));
    assert(!Matches(0, false, true));
    for (unsigned words = 16; words <= MaxWords; ++words) {
        std::vector<std::uint32_t> original(words);
        for (unsigned i = 0; i < words; ++i) original[i] = 0x9e3779b9u * (i + 1u);
        std::vector<unsigned char> upload(PaddedBytes(words), 0);
        std::memcpy(upload.data(), original.data(), words * 4u);
        assert(upload.size() >= words * 4u && upload.size() % 16u == 0);
        for (unsigned i = 0; i < words; ++i) {
            const unsigned offset = VectorIndex(i) * 16u + Component(i) * 4u;
            assert(offset == i * 4u);
            std::uint32_t restored = 0;
            std::memcpy(&restored, upload.data() + offset, 4);
            assert(restored == original[i]);
        }
        for (unsigned i = words * 4u; i < upload.size(); ++i) assert(upload[i] == 0);
    }
}
