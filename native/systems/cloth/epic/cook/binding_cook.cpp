// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/ClothingSystemRuntimeCommon/Private/Utils/ClothingMeshUtils.cpp (render mesh
//   to sim mesh binding), ClothingAsset.cpp (what the binding stores)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Builds a CRBD blob: the render vertices embedded in one sim LOD, plus the render
// vertices themselves when they can blend with their skinned position.

#include "ages/cloth/mesh.hpp"

#include "../mesh/normals.hpp"
#include "cook.hpp"
#include "render_flags.hpp"

namespace ages {
namespace cloth {

ages_result cook_binding(Host host, const AssetView& asset, const BindingCookInput& in, const ages_writer* out)
{
    if (in.lod >= uint32_t(asset.lod_count)) return AGES_ERR_INVALID_ARG;
    const LodView& sim = asset.lods[in.lod];
    // Source indices are 16 bits (5.9 FMeshToMeshVertData).
    if (sim.particle_count > 0x10000) return AGES_ERR_INVALID_ARG;

    HostAllocator alloc = {host.api()};
    const bool multiple = (in.flags & AGES_CLOTH_BIND_MULTIPLE_INFLUENCES) && in.kernel_max_distance > 0;
    const uint32_t influences = multiple ? uint32_t(kMaxInfluencesPerRenderVertex) : 1u;
    const uint32_t vertices = uint32_t(in.positions.count);

    Array<Vec3> sim_normals(host, AGES_MEM_TEMP);
    Array<MeshToMeshVertData> mapping(host, AGES_MEM_TEMP);
    if (!sim_normals.resize(uint32_t(sim.particle_count)) || !mapping.resize(vertices * influences))
        return AGES_ERR_OUT_OF_MEMORY;
    compute_vertex_normals(sim.mesh, sim.positions.data, sim.particle_count, sim_normals.data());

    const int32_t written = generate_mesh_to_mesh_vert_data(
        alloc, in.positions, in.normals, in.tangents, sim.positions,
        View<const Vec3>{sim_normals.data(), sim.particle_count}, sim.mesh.elements, sim.map(AGES_CLOTH_MAP_MAX_DISTANCE),
        in.flags & AGES_CLOTH_BIND_SMOOTH_TRANSITIONS, multiple ? 1u : 0u, multiple ? in.kernel_max_distance : 0,
        mapping.data());
    if (written != int32_t(mapping.size())) return AGES_CLOTH_ERR_DEGENERATE_MESH;

    for (uint32_t v = 0; v < vertices; ++v) {
        uint32_t bits = 0;
        if (!in.tangents.count)
            bits = kRenderTangentAbsent;
        else if (in.tangents[int32_t(v)].w < 0)
            bits = kRenderTangentNegative;
        for (uint32_t k = 0; k < influences; ++k) mapping[v * influences + k].padding = bits;
    }

    BlobBuilder blob(host);
    const int32_t lod = int32_t(in.lod);
    const uint32_t required = kSectionRequired;
    const uint32_t info[2] = {vertices, influences};
    blob.add(kTagRINF, lod, required, 4, info, 2);
    blob.add(kTagRMAP, lod, required, uint32_t(sizeof(MeshToMeshVertData)), mapping.data(), mapping.size());
    if (in.influences.count) {
        blob.add(kTagRPOS, lod, required, uint32_t(sizeof(Vec3)), in.positions.data, vertices);
        blob.add(kTagRNRM, lod, required, uint32_t(sizeof(Vec3)), in.normals.data, vertices);
        if (in.tangents.count) blob.add(kTagRTAN, lod, required, uint32_t(sizeof(Vec4)), in.tangents.data, vertices);
        blob.add(kTagRINL, lod, required, uint32_t(sizeof(BoneInfluence)), in.influences.data, vertices);
    }
    return blob.finish(AGES_CLOTH_BLOB_BINDING, uint32_t(asset.lod_count), asset.header->content_hash, true, out);
}

}  // namespace cloth
}  // namespace ages
