// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/ChaosCloth/Source/ChaosCloth/Private/ChaosCloth/ChaosClothingSimulationMesh.cpp
//   (WrapDeformLOD), Engine/Source/Runtime/ClothingSystemRuntimeCommon/Private/Utils/ClothingMeshUtils.cpp
//   (GetPointBaryAndDistWithNormals, which this inverts)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// A mapped point is  sum b_k * P_k + W * sum b_k * N_k  with (b, W) from the cook:
// the normal offset is barycentric-weighted, which reproduces the rest pose
// exactly (5.9 WrapDeformLOD adds W once per corner instead).
//
// source_mesh_vert_indices[3] is the share of the skinned render vertex in
// 1/65535 (0xFFFF = fully skinned); each influence blends with its own share.
// `padding` carries render flags (kRenderTangent*).

#include "ages/cloth/mesh.hpp"

#include "../cook/render_flags.hpp"

namespace ages {
namespace cloth {

namespace {

Vec3 mapped_point(const Real bary_and_dist[4], const uint16_t* indices, const Vec3* positions, const Vec3* normals)
{
    const int32_t i0 = indices[0], i1 = indices[1], i2 = indices[2];
    const Vec3 p = positions[i0] * bary_and_dist[0] + positions[i1] * bary_and_dist[1] + positions[i2] * bary_and_dist[2];
    const Vec3 n = normals[i0] * bary_and_dist[0] + normals[i1] * bary_and_dist[1] + normals[i2] * bary_and_dist[2];
    return p + n * bary_and_dist[3];
}

// skinned * (1 - cloth) + simulated * cloth, reading `skinned` only when it counts.
Vec3 blend(const Vec3& simulated, const Vec3* skinned, int32_t v, Real cloth)
{
    if (!skinned || cloth >= Real(1)) return simulated;
    return skinned[v] * (Real(1) - cloth) + simulated * cloth;
}

}  // namespace

void wrap_deform(const WrapDeformInput& in, int32_t begin, int32_t end, Vec3* out_positions, Vec3* out_normals,
                 Vec4* out_tangents)
{
    const int32_t influences = in.influence_count;
    for (int32_t v = begin; v < end; ++v) {
        const MeshToMeshVertData* data = &in.mapping[v * influences];
        Vec3 position(0), normal(0), tangent(0);
        Real total = 0;
        for (int32_t k = 0; k < influences; ++k) {
            const MeshToMeshVertData& d = data[k];
            const Real weight = influences == 1 ? Real(1) : d.weight;
            if (!(weight > 0)) continue;
            const uint16_t skin_share = d.source_mesh_vert_indices[3];
            const Real cloth = skin_share == 0 ? Real(1) : Real(1) - Real(skin_share) / Real(65535);
            Vec3 p(0), n(0), t(0);
            if (!in.skinned_positions || cloth > 0) {
                p = mapped_point(d.position_bary_and_dist, d.source_mesh_vert_indices, in.sim_positions, in.sim_normals);
                if (out_normals)
                    n = mapped_point(d.normal_bary_and_dist, d.source_mesh_vert_indices, in.sim_positions, in.sim_normals) - p;
                if (out_tangents)
                    t = mapped_point(d.tangent_bary_and_dist, d.source_mesh_vert_indices, in.sim_positions, in.sim_normals) - p;
            }
            position += blend(p, in.skinned_positions, v, cloth) * weight;
            if (out_normals) normal += blend(n.get_safe_normal(), in.skinned_normals, v, cloth) * weight;
            if (out_tangents) tangent += blend(t.get_safe_normal(), in.skinned_tangents, v, cloth) * weight;
            total += weight;
        }
        if (total > 0 && total != Real(1)) position *= Real(1) / total;
        out_positions[v] = position;
        if (out_normals) out_normals[v] = normal.get_safe_normal();
        if (out_tangents) {
            const Vec3 t = tangent.get_safe_normal();
            out_tangents[v] = Vec4{t.x, t.y, t.z, (data[0].padding & kRenderTangentNegative) ? Real(-1) : Real(1)};
        }
    }
}

}  // namespace cloth
}  // namespace ages
