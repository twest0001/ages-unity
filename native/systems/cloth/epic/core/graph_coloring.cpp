// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/GraphColoring.h,
//   Private/Chaos/GraphColoring.cpp (ComputeGraphColoringParticlesOrRange)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// AGES changes: FColorSet and TArray become host arrays; each particle keeps a bit
// set of used colours, grown in 64-colour words.

#include "epic/core/coloring.hpp"

namespace ages {
namespace cloth {

bool compute_graph_coloring(Host host, const int32_t* elements, int32_t count, int32_t arity, int32_t particle_count,
                            const Real* inv_m, Coloring& out)
{
    out.order.clear();
    out.offsets.clear();
    if (count <= 0 || arity <= 0 || particle_count <= 0) return out.offsets.push(0);

    uint32_t words = 1;  // 64 colours per word
    Array<uint64_t> used(host, AGES_MEM_TEMP);
    Array<int32_t> color_of(host, AGES_MEM_TEMP);
    if (!used.resize(uint32_t(particle_count) * words) || !color_of.resize(uint32_t(count))) return false;

    int32_t max_color = kIndexNone;
    for (int32_t c = 0; c < count; ++c) {
        const int32_t* nodes = elements + size_t(c) * size_t(arity);
        // Find the first colour not already used by a dynamic node of this constraint.
        int32_t color = 0;
        for (;;) {
            bool taken = false;
            if (uint32_t(color) < words * 64) {
                for (int32_t n = 0; n < arity; ++n) {
                    const int32_t node = nodes[n];
                    if (inv_m && inv_m[node] == Real(0)) continue;
                    if (used[uint32_t(node) * words + uint32_t(color) / 64] >> (uint32_t(color) % 64) & 1u) {
                        taken = true;
                        break;
                    }
                }
            }
            if (!taken) break;
            ++color;
        }
        if (uint32_t(color) >= words * 64) {
            const uint32_t bigger = words * 2;
            Array<uint64_t> grown(host, AGES_MEM_TEMP);
            if (!grown.resize(uint32_t(particle_count) * bigger)) return false;
            for (int32_t p = 0; p < particle_count; ++p)
                for (uint32_t w = 0; w < words; ++w) grown[uint32_t(p) * bigger + w] = used[uint32_t(p) * words + w];
            used.swap(grown);
            words = bigger;
        }
        if (color > max_color) max_color = color;
        for (int32_t n = 0; n < arity; ++n) {
            const int32_t node = nodes[n];
            used[uint32_t(node) * words + uint32_t(color) / 64] |= uint64_t(1) << (uint32_t(color) % 64);
        }
        color_of[uint32_t(c)] = color;
    }

    const int32_t num_colors = max_color + 1;
    if (!out.offsets.resize(uint32_t(num_colors) + 1) || !out.order.resize(uint32_t(count))) return false;
    for (int32_t c = 0; c < count; ++c) ++out.offsets[uint32_t(color_of[uint32_t(c)]) + 1];
    for (int32_t k = 1; k <= num_colors; ++k) out.offsets[uint32_t(k)] += out.offsets[uint32_t(k - 1)];
    Array<int32_t> cursor(host, AGES_MEM_TEMP);
    if (!cursor.append(out.offsets.data(), uint32_t(num_colors))) return false;
    for (int32_t c = 0; c < count; ++c) out.order[uint32_t(cursor[uint32_t(color_of[uint32_t(c)])]++)] = c;
    return true;
}

}  // namespace cloth
}  // namespace ages
