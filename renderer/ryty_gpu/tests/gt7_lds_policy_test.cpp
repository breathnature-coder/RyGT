// SPDX-License-Identifier: GPL-2.0-or-later
// FIX-GT7-925: exercise the actual mode decoder and safety gate.
#include "video_core/renderer_vulkan/tess_lds_scratch.h"
#include <cassert>
#include <cstdlib>

using namespace Vulkan;
static_assert(TessLdsModeFromSetting(nullptr) == 0);
static_assert(TessLdsModeFromSetting("") == 0);
static_assert(TessLdsModeFromSetting("0") == 0);
static_assert(TessLdsModeFromSetting("1") == 1);
static_assert(TessLdsModeFromSetting("2") == 2);
static_assert(TessLdsBlocksPreparation(TessLdsModeFromSetting("x"), nullptr));
static_assert(TessLdsBlocksPreparation(1, ""));
static_assert(TessLdsBlocksPreparation(2, "0"));
static_assert(!TessLdsBlocksPreparation(2, "1"));
static_assert(!TessLdsBlocksPreparation(0, nullptr));
static_assert(TessLdsModeForMask(2, ~0u, 0xcccc9999u) == 0);
static_assert(TessLdsModeForMask(2, ~0u, ~0u) == 2);

int main(int argc, char** argv) {
    assert(argc == 2);
    const auto expected = static_cast<unsigned>(std::strtoul(argv[1], nullptr, 10));
    assert(ConfiguredTessLdsMode() == expected);
    assert(TessLdsBlocksPreparation(ConfiguredTessLdsMode(), nullptr) == (expected != 0));
}
