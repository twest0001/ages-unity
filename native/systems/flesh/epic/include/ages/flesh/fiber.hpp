// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Math/Poisson.h
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Math/Krylov.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Muscle fiber field: contract implemented by track B in epic/cook/, called by
// asset cooking. Solves Laplace(u) = 0 over the muscle's tets with u = 1 on the
// origin vertices and u = 2 on the insertion vertices; the fiber of a tet is the
// normalized gradient of u.
#ifndef AGES_FLESH_FIBER_HPP
#define AGES_FLESH_FIBER_HPP

#include "ages/flesh/solver.hpp"

namespace ages {
namespace flesh {

// muscle_tets: indices into tets. out_fibers[i] belongs to muscle_tets[i]: an
// orthonormal basis with det +1 whose first column points origin -> insertion.
// A tet with a zero gradient gets the muscle's origin-to-insertion direction.
// AGES_ERR_INVALID_ARG for no origin, no insertion or no tet.
ages_result fiber_field(Host host, const ages_vec3* rest, uint32_t vertex_count,
                        const uint32_t (*tets)[4], const uint32_t* muscle_tets, uint32_t muscle_tet_count,
                        const uint32_t* origins, uint32_t origin_count,
                        const uint32_t* insertions, uint32_t insertion_count,
                        Mat3* out_fibers);

} // namespace flesh
} // namespace ages

#endif
