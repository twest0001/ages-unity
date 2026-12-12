// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/GraphColoring.h,
//   Private/Chaos/GraphColoring.cpp (ComputeGraphColoringParticlesOrRange)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Greedy constraint-graph colouring over particle indices. Constraints that share a
// dynamic particle get different colours; kinematic particles (inv_m == 0) are never
// written, so they do not conflict. The result depends only on the constraint list
// and which particles are kinematic. Used on MAIN or in a cook, never in a step.
#ifndef AGES_CLOTH_COLORING_HPP
#define AGES_CLOTH_COLORING_HPP

#include "ages/cloth/math.hpp"
#include "ages/core/array.hpp"

namespace ages {
namespace cloth {

struct Coloring {
    Array<int32_t> order;    // constraint indices, colour by colour, each colour in input order
    Array<int32_t> offsets;  // colour c is order[offsets[c] .. offsets[c + 1])
    void init(Host host)
    {
        order.init(host);
        offsets.init(host);
    }
    int32_t num_colors() const { return offsets.size() ? int32_t(offsets.size()) - 1 : 0; }
};

// `elements` holds count * arity particle indices in [0, particle_count). `inv_m`
// may be null (every particle dynamic). Returns false when out of memory.
bool compute_graph_coloring(Host host, const int32_t* elements, int32_t count, int32_t arity, int32_t particle_count,
                            const Real* inv_m, Coloring& out);

}  // namespace cloth
}  // namespace ages

#endif  // AGES_CLOTH_COLORING_HPP
