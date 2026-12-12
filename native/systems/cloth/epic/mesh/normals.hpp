// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/TriangleMesh.cpp (GetFaceNormals, GetPointNormals)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Vertex normals of a sim mesh. The cook, the binding embedding and the post-step
// normals all use this, so a binding reproduces its rest pose exactly.
//
// Winding: AGES front face = cross(b - a, c - a) (ages_cloth.h). 5.9 takes
// cross(P2 - P0, P1 - P0) in its own winding convention; the operands are swapped
// here, and every ported face normal must do the same.
#ifndef AGES_CLOTH_NORMALS_HPP
#define AGES_CLOTH_NORMALS_HPP

#include "ages/cloth/mesh.hpp"

namespace ages {
namespace cloth {

// Unit normal of triangle (a, b, c), zero for a degenerate one.
Vec3 face_normal(const Vec3& a, const Vec3& b, const Vec3& c);

// Unit face normals summed over each particle's triangles (point-to-triangle CSR),
// then normalized; zero for a particle without a usable triangle. No allocation.
// Writes [begin, end), so it can run inside parallel_chunks.
void compute_vertex_normals_range(const TriangleMeshView& mesh, const Vec3* positions, int32_t begin, int32_t end,
                                  Vec3* out_normals);
inline void compute_vertex_normals(const TriangleMeshView& mesh, const Vec3* positions, int32_t particle_count,
                                   Vec3* out_normals)
{
    compute_vertex_normals_range(mesh, positions, 0, particle_count, out_normals);
}

}  // namespace cloth
}  // namespace ages

#endif
