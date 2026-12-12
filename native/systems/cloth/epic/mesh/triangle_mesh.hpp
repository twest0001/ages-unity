// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/TriangleMesh.h, SegmentMesh.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Cook-time topology of a sim LOD: the owned storage behind a TriangleMeshView.
#ifndef AGES_CLOTH_TRIANGLE_MESH_HPP
#define AGES_CLOTH_TRIANGLE_MESH_HPP

#include "ages/cloth/mesh.hpp"
#include "ages/core/array.hpp"

namespace ages {
namespace cloth {

struct Topology {
    Array<Tri> elements;
    Array<int32_t> edges;              // pairs, sorted, unique (5.9 FSegmentMesh)
    Array<int32_t> bending_elements;   // quads (5.9 GetUniqueAdjacentElements)
    Array<int32_t> crossing_edges;     // pairs: [2], [3] of each bending element
    Array<int32_t> point_to_triangle_offsets;  // particle_count + 1
    Array<int32_t> point_to_triangle;

    void init(Host host);
    TriangleMeshView view() const;
};

// `elements` must already hold only valid, non-degenerate triangles. False on
// allocation failure.
bool build_topology(Host host, Topology& topology, int32_t particle_count);

}  // namespace cloth
}  // namespace ages

#endif
