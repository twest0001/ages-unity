// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/GraphColoring.h
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/GraphColoring.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Greedy element colouring (ComputeGraphColoringParticlesOrRange, N = 4): each
// tet takes the first colour that no dynamic vertex of it has used. Changed:
// per-vertex bit sets, and a flat colour-ordered result.
#include "ages/flesh/solver.hpp"

namespace ages {
namespace flesh {
namespace {

// Colours each tet using `words` 64-bit words per vertex. Returns 1 when done,
// 0 when more words are needed, -1 when out of memory.
int try_color(const uint32_t (*tets)[4], uint32_t tet_count, const float* inv_mass, uint32_t vertex_count,
              uint32_t words, Array<uint64_t>& used, Array<uint32_t>& color_of, uint32_t* color_count)
{
    const uint64_t total = uint64_t(vertex_count) * words;
    if (total > 0xFFFFFFFFull || !used.resize(uint32_t(total))) return -1;
    for (uint32_t i = 0; i < uint32_t(total); ++i) used[i] = 0;
    *color_count = 0;
    for (uint32_t t = 0; t < tet_count; ++t) {
        uint32_t color = words * 64u;
        for (uint32_t w = 0; w < words && color == words * 64u; ++w) {
            uint64_t taken = 0;
            for (int k = 0; k < 4; ++k)
                if (inv_mass[tets[t][k]] != 0.0f) taken |= used[tets[t][k] * words + w];
            if (taken != ~0ull) color = w * 64u + uint32_t(__builtin_ctzll(~taken));
        }
        if (color == words * 64u) return 0;
        for (int k = 0; k < 4; ++k) used[tets[t][k] * words + color / 64u] |= 1ull << (color % 64u);
        color_of[t] = color;
        if (color + 1 > *color_count) *color_count = color + 1;
    }
    return 1;
}

} // namespace

bool color_tets(Host host, const uint32_t (*tets)[4], uint32_t tet_count,
                const float* inv_mass, uint32_t vertex_count,
                Array<uint32_t>* order, Array<uint32_t>* color_start)
{
    Array<uint64_t> used(host, AGES_MEM_TEMP);
    Array<uint32_t> color_of(host, AGES_MEM_TEMP);
    if (!color_of.resize(tet_count) || !order->resize(tet_count)) return false;
    uint32_t color_count = 0;
    for (uint32_t words = 2;; words *= 2) {
        const int r = try_color(tets, tet_count, inv_mass, vertex_count, words, used, color_of, &color_count);
        if (r < 0) return false;
        if (r > 0) break;
    }
    // Stable counting sort by colour.
    if (!color_start->resize(color_count + 1)) return false;
    for (uint32_t c = 0; c <= color_count; ++c) (*color_start)[c] = 0;
    for (uint32_t t = 0; t < tet_count; ++t) ++(*color_start)[color_of[t] + 1];
    for (uint32_t c = 0; c < color_count; ++c) (*color_start)[c + 1] += (*color_start)[c];
    for (uint32_t t = 0; t < tet_count; ++t) (*order)[(*color_start)[color_of[t]]++] = t;
    for (uint32_t c = color_count; c > 0; --c) (*color_start)[c] = (*color_start)[c - 1];
    (*color_start)[0] = 0;
    return true;
}

} // namespace flesh
} // namespace ages
