// SPDX-License-Identifier: GPL-2.0-or-later
// PERF-GT7-929: compare every returned binding with the expected immutable bytes.
#include "video_core/renderer_vulkan/gt7_constant_reuse.h"
#include <cassert>
#include <cstring>
#include <memory>
#include <random>
#include <utility>
#include <vector>

using Bytes = std::vector<unsigned char>;
using Memo = Vulkan::Gt7ConstantReuse<std::size_t>;

int main() {
    auto a = std::make_unique<Memo>();
    auto b = std::make_unique<Memo>();
    std::vector<Bytes> saved;
    Bytes guest(4096, 3);
    bool readable = true, fault = false, partial = false, mutate = false;
    auto get = [&](std::uint64_t list, std::uint64_t addr, std::size_t n) {
        return a->Try(list, addr, n, [&] { return readable; },
            [&](const void* ref, bool& same) {
                same = std::memcmp(guest.data(), ref, n) == 0;
                return !fault;
            },
            [&](void* ref) {
                std::memcpy(ref, guest.data(), partial ? n / 2 : n);
                if (mutate) guest[0] ^= 1;
                return !partial;
            },
            [&](const unsigned char* ref) {
                saved.emplace_back(ref, ref + n);
                return saved.size() - 1;
            });
    };
    constexpr std::uint64_t ptr = 0x10001000;
    assert(!get(0, ptr, 1) && !get(1, 0, 1));
    assert(!get(1, ptr, 0) && !get(1, ptr, 4097));
    assert(!get(1, ptr, 4096) && saved.empty());
    assert(get(1, ptr, 4096) == 0);
    assert(get(1, ptr, 4096) == 0 && saved.size() == 1);
    guest.back() ^= 1;
    assert(get(1, ptr, 4096) == 1 && saved.back() == guest);
    assert(saved.front().back() == 3);
    readable = false;
    assert(!get(1, ptr, 4096));
    readable = true;
    assert(get(1, ptr, 4096) == 2);
    fault = true;
    assert(!get(1, ptr, 4096));
    fault = false;
    assert(get(1, ptr, 4096) == 3);
    partial = true;
    guest.front() ^= 1;
    assert(!get(1, ptr, 4096) && saved.size() == 4);
    partial = false;
    mutate = true;
    const auto before = guest;
    assert(get(1, ptr, 4096) == 4 && saved.back() == before);
    mutate = false;
    assert(get(1, ptr, 4096) == 5 && saved.back() == guest);
    assert(!get(2, ptr, 4096));
    assert(get(2, ptr, 4096) == 6);
    std::swap(a, b);
    assert(!get(2, ptr, 4096));
    assert(get(2, ptr, 4096) == 7);
    std::swap(a, b);
    assert(get(2, ptr, 4096) == 6);
    assert(!get(2, ptr, 1));
    assert(get(2, ptr, 1) == 8 && get(2, ptr, 1) == 8);
    // Same slot by construction. Never let a collision substitute another binding.
    assert(!get(2, ptr ^ 3, 2));
    assert(!get(2, ptr, 1));

    std::mt19937 rng(929);
    std::uint64_t list = 10;
    std::size_t hits = 0;
    for (int k = 0; k < 50000; ++k) {
        if (k % 300 == 0) ++list;
        const auto key = rng() % 24;
        const auto addr = ptr + key * 8192;
        const std::size_t n = 1 + (key * 191) % 4096;
        if (rng() % 8 == 0) guest[rng() % n] ^= 1;
        const auto count = saved.size();
        if (auto i = get(list, addr, n)) {
            assert(*i < saved.size() && saved[*i].size() == n);
            assert(std::memcmp(saved[*i].data(), guest.data(), n) == 0);
            hits += saved.size() == count;
        }
    }
    assert(hits > 0);
}
