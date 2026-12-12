// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/ChaosCloth/Source/ChaosCloth/Private/ChaosCloth/ChaosClothingSimulationMesh.cpp,
//   Engine/Source/Runtime/ClothingSystemRuntimeCommon/Private/Utils/ClothingMeshUtils.cpp (SkinPhysicsMesh)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changed from 5.9: skin matrices are indexed by asset bone, the 12-way switch is a
// loop in the same order (last influence first), and the output goes straight to
// solver space (the matrices already include component -> solver).

#include "ages/cloth/mesh.hpp"

namespace ages {
namespace cloth {

namespace {

// Affine map p -> linear * p + translation.
SkinMatrix affine_trs(const RigidTransform3& t)  // scale, then rotate, then translate (FTransform)
{
    SkinMatrix m;
    const Vec3 columns[3] = {t.rotation.rotate_vector(Vec3(t.scale.x, 0, 0)),   // AGES-AXIS-OK: matrix basis column
                             t.rotation.rotate_vector(Vec3(0, t.scale.y, 0)),   // AGES-AXIS-OK: matrix basis column
                             t.rotation.rotate_vector(Vec3(0, 0, t.scale.z))};  // AGES-AXIS-OK: matrix basis column
    for (int c = 0; c < 3; ++c) {
        m.linear.m[0][c] = columns[c].x;
        m.linear.m[1][c] = columns[c].y;
        m.linear.m[2][c] = columns[c].z;  // AGES-AXIS-OK: matrix row
    }
    m.translation = t.translation;
    return m;
}

// outer(inner(p))
SkinMatrix compose(const SkinMatrix& outer, const SkinMatrix& inner)
{
    SkinMatrix r;
    r.linear = outer.linear * inner.linear;
    r.translation = outer.linear * inner.translation + outer.translation;
    return r;
}

}  // namespace

// `inverse_bind` is a cooked IBND entry: it applies rotate, then translate, then
// scale, the exact inverse of a bind transform with any (per-axis) scale. With unit
// scale this is the same map as an ordinary RigidTransform3.
SkinMatrix make_skin_matrix(const RigidTransform3& inverse_bind, const RigidTransform3& bone,
                            const RigidTransform3& to_solver)
{
    RigidTransform3 rigid = inverse_bind;
    rigid.scale = Vec3(1);
    SkinMatrix ib = affine_trs(rigid);
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) ib.linear.m[r][c] *= inverse_bind.scale[r];
        ib.translation[r] *= inverse_bind.scale[r];
    }
    return compose(affine_trs(to_solver), compose(affine_trs(bone), ib));
}

void skin_sim_mesh(View<const Vec3> ref_positions, View<const Vec3> ref_normals, View<const BoneInfluence> influences,
                   const SkinMatrix* skin_matrices, int32_t bone_count, int32_t begin, int32_t end, Vec3* out_positions,
                   Vec3* out_normals)
{
    for (int32_t i = begin; i < end; ++i) {
        const BoneInfluence& inf = influences[i];
        const Vec3 ref_p = ref_positions[i];
        const Vec3 ref_n = ref_normals[i];
        Vec3 p(0), n(0);
        const int32_t count = inf.count < 12 ? inf.count : 12;
        for (int32_t k = count - 1; k >= 0; --k) {
            const int32_t bone = inf.bones[k];
            if (bone >= bone_count) continue;
            const SkinMatrix& m = skin_matrices[bone];
            p += m.transform_position(ref_p) * inf.weights[k];
            n += m.transform_vector(ref_n) * inf.weights[k];
        }
        out_positions[i] = p;
        out_normals[i] = n.size_squared() > kSmallNumber ? n.get_unsafe_normal() : n;
    }
}

}  // namespace cloth
}  // namespace ages
