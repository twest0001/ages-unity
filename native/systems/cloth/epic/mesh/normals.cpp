// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/TriangleMesh.cpp (GetFaceNormals, GetPointNormals)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "normals.hpp"

namespace ages {
namespace cloth {

Vec3 face_normal(const Vec3& a, const Vec3& b, const Vec3& c)
{
    return Vec3::cross(b - a, c - a).get_safe_normal();
}

void compute_vertex_normals_range(const TriangleMeshView& mesh, const Vec3* positions, int32_t begin, int32_t end,
                                  Vec3* out_normals)
{
    for (int32_t i = begin; i < end; ++i) {
        Vec3 sum(0);
        for (int32_t k = mesh.point_to_triangle_offsets[i]; k < mesh.point_to_triangle_offsets[i + 1]; ++k) {
            const Tri& t = mesh.elements[mesh.point_to_triangle[k]];
            sum += face_normal(positions[t.v[0]], positions[t.v[1]], positions[t.v[2]]);
        }
        out_normals[i] = sum.get_safe_normal();
    }
}

}  // namespace cloth
}  // namespace ages
