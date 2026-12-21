// SPDX-License-Identifier: GPL-2.0-or-later
// PERF-GT7-938: exact measured shaders with many static flatbuf reads.
// Use a std140 uvec4 array, preserving the original dword byte offsets.
#pragma once
#include <array>
#include <cstdint>
namespace Shader::Gt7UniformFlat {
inline constexpr std::array<std::uint64_t,7> Vertex{
    0xbfa922ca,0x336b946e,0x53124176,0xaa11f7b2,0xe2352221,0x9a3b971c,0xc6113ba0};
inline constexpr std::array<std::uint64_t,5> Fragment{
    0x0b1b18e3,0x31f6e05d,0x0989107a,0xbd05ef1d,0x218c185a};
inline constexpr std::uint32_t MaxWords=1024; // 4 KiB, below Vulkan's minimum UBO range
constexpr bool Matches(std::uint64_t hash, bool vertex, bool fragment) {
    if (vertex == fragment) return false;
    if (vertex) { for (auto h : Vertex) if (h==hash) return true; }
    else { for (auto h : Fragment) if (h==hash) return true; }
    return false;
}
constexpr bool Eligible(bool requested, bool vertex, bool fragment, bool dynamic_or_dma,
                        std::uint64_t hash, std::uint32_t words) {
    return requested && !dynamic_or_dma && words>=16 && words<=MaxWords &&
           Matches(hash,vertex,fragment);
}
constexpr std::uint32_t Vectors(std::uint32_t words) { return (words+3u)/4u; }
constexpr std::uint32_t PaddedBytes(std::uint32_t words) { return Vectors(words)*16u; }
constexpr std::uint32_t VectorIndex(std::uint32_t word) { return word/4u; }
constexpr std::uint32_t Component(std::uint32_t word) { return word%4u; }
} // namespace Shader::Gt7UniformFlat
