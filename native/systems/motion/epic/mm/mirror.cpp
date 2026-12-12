// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/Animation/AnimationRuntime.cpp (MirrorPose, MirrorVector, MirrorQuat),
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchMirrorDataCache.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "mirror.hpp"

#include "ages/core/dmath.hpp"

namespace ages {
namespace motion {
namespace mm {

using anim::Transform;

namespace {

ages_vec3 mirror_vector(ages_vec3 v, ages_vec3 n)
{
    return dmath::sub(v, dmath::scale(n, 2.0f * dmath::dot(v, n)));
}

// The rotation reflected across the plane normal to n.
ages_quat mirror_quat(ages_quat q, ages_vec3 n)
{
    const float k = 2.0f * (q.x * n.x + q.y * n.y + q.z * n.z);  // AGES-AXIS-OK: quaternion parts
    return ages_quat{k * n.x - q.x, k * n.y - q.y, k * n.z - q.z, q.w};  // AGES-AXIS-OK: quaternion parts
}

ages_quat parent_ref(const Mirror& m, uint32_t bone)
{
    const int32_t p = m.parents[bone];
    return p < 0 ? dmath::quat_identity() : m.ref[p];
}

// The transform of `source` carried over to the other side as `target`.
ages_transform mirror_bone(const Mirror& m, const ages_transform& in, uint32_t source, uint32_t target)
{
    const ages_quat source_parent = parent_ref(m, source);
    const ages_quat target_parent_inv = dmath::quat_conjugate(parent_ref(m, target));
    ages_transform out = in;
    out.pos = dmath::quat_rotate(target_parent_inv,
                                 mirror_vector(dmath::quat_rotate(source_parent, in.pos), m.normal));
    ages_quat q = mirror_quat(dmath::quat_mul(source_parent, in.rot), m.normal);
    q = dmath::quat_mul(q, dmath::quat_mul(dmath::quat_conjugate(mirror_quat(m.ref[source], m.normal)),
                                           m.ref[target]));
    out.rot = dmath::quat_normalize(dmath::quat_mul(target_parent_inv, q));
    return out;
}

}  // namespace

void mirror_pose(const Mirror& m, ages_transform* local)
{
    for (uint32_t target = 0; target < m.bone_count; ++target) {
        const uint32_t source = uint32_t(m.partners[target]);
        if (source == target) {
            local[target] = mirror_bone(m, local[target], target, target);
        } else if (source > target) {
            const ages_transform to_target = mirror_bone(m, local[source], source, target);
            const ages_transform to_source = mirror_bone(m, local[target], target, source);
            local[target] = to_target;
            local[source] = to_source;
        }
    }
}

Transform mirror_root(const Mirror& m, const Transform& t)
{
    const ages_quat ref = m.ref[0];
    Transform out = t;
    out.t = mirror_vector(t.t, m.normal);
    out.q = dmath::quat_normalize(dmath::quat_mul(
        mirror_quat(t.q, m.normal), dmath::quat_mul(dmath::quat_conjugate(mirror_quat(ref, m.normal)), ref)));
    return out;
}

}  // namespace mm
}  // namespace motion
}  // namespace ages
