// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/ClothingSystemRuntimeCommon/Private/ClothingAsset.cpp (BuildLodTransitionData)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// As in 5.9: no max-distance map, no smooth transitions, one influence. One entry
// per `from` particle, indices into the `to` LOD's particles.

#include "ages/cloth/mesh.hpp"

#include "../mesh/normals.hpp"
#include "cook.hpp"

namespace ages {
namespace cloth {

bool cook_lod_transition(HostAllocator& alloc, View<const Vec3> from_positions, View<const Vec3> from_normals,
                         View<const Vec3> to_positions, const TriangleMeshView& to_mesh,
                         Array<MeshToMeshVertData>& out)
{
    const Host host(alloc.host);
    Array<Vec3> to_normals(host, AGES_MEM_TEMP);
    if (!to_normals.resize(uint32_t(to_positions.count)) || !out.resize(uint32_t(from_positions.count))) return false;
    compute_vertex_normals(to_mesh, to_positions.data, to_positions.count, to_normals.data());
    const int32_t written = generate_mesh_to_mesh_vert_data(
        alloc, from_positions, from_normals, View<const Vec4>{nullptr, 0}, to_positions,
        View<const Vec3>{to_normals.data(), to_positions.count}, to_mesh.elements, View<const Real>{nullptr, 0},
        0, 0, 0, out.data());
    return written == from_positions.count;
}

}  // namespace cloth
}  // namespace ages
