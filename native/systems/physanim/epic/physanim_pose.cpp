// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/PhysicsEngine/PhysAnim.cpp (PerformBlendPhysicsBones)
// Copyright Epic Games, Inc. All Rights Reserved.
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Blends simulated bodies into the animated pose, parent-relative. Changes: model
// space instead of world space; one pass over arrays; bones that nothing affects
// are copied unchanged; a negative weight marks a body that only serves as a
// parent frame.
#include "ages/core/dmath.hpp"
#include "ages/epic/ages_physanim_epic.h"

namespace ages::physanim::epic {
namespace {

namespace dm = ages::dmath;

float divide(float a, float b) { return b > 1e-8f || b < -1e-8f ? a / b : 0.0f; }
ages_vec3 divide(const ages_vec3& a, const ages_vec3& b)
{
    return dm::v3(divide(a.x, b.x), divide(a.y, b.y), divide(a.z, b.z));  // component-wise
}

// child expressed relative to parent (inverse of dmath::transform_compose).
ages_transform relative(const ages_transform& parent, const ages_transform& child)
{
    const ages_quat inverse = dm::quat_conjugate(parent.rot);
    ages_transform out = {};
    out.rot = dm::quat_normalize(dm::quat_mul(inverse, child.rot));
    out.pos = divide(dm::quat_rotate(inverse, dm::sub(child.pos, parent.pos)), parent.scale);
    out.scale = divide(child.scale, parent.scale);
    return out;
}

ages_quat nlerp(const ages_quat& a, const ages_quat& b, float t)
{
    const float sign = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0.0f ? -1.0f : 1.0f;
    const float s = (1.0f - t) * sign;
    return dm::quat_normalize(ages_quat{a.x * s + b.x * t, a.y * s + b.y * t, a.z * s + b.z * t, a.w * s + b.w * t});
}

// The transform a child of `bone` is expressed against (UE's UpdateWorldBoneTM):
// the nearest ancestor-or-self body's physical transform, followed by the locals
// below it. Without such a body this is the bone's own result.
ages_transform physical_parent(const int32_t* parents, int32_t bone, const int32_t* body_of_bone,
                               const ages_transform* body_model, const float* body_weight, const ages_transform* locals,
                               const ages_transform* out_model)
{
    ages_transform below = {};
    below.rot = dm::quat_identity();
    below.scale = dm::v3(1.0f, 1.0f, 1.0f);
    for (int32_t at = bone; at >= 0; at = parents[at]) {
        const int32_t body = body_of_bone[at];
        if (body >= 0 && body_weight[body] != 0.0f) {  // < 0: reference only, see post_range
            ages_transform physical = body_model[body];
            physical.scale = out_model[at].scale;  // a body's transform carries no scale
            return dm::transform_compose(physical, below);
        }
        below = dm::transform_compose(locals[at], below);
    }
    return out_model[bone];
}

}  // namespace

void blend_pose(const int32_t* parents, uint32_t bone_count, const ages_transform* anim_model,
                const int32_t* body_of_bone, const ages_transform* body_model, const float* body_weight,
                ages_transform* local_scratch, ages_transform* out_model)
{
    // Animated locals first: out_model may alias anim_model. _pad1 of a scratch
    // entry then marks a bone whose result differs from the animation.
    for (uint32_t i = 0; i < bone_count; ++i) {
        local_scratch[i] = parents[i] >= 0 ? relative(anim_model[parents[i]], anim_model[i]) : anim_model[i];
        local_scratch[i]._pad0 = local_scratch[i]._pad1 = 0.0f;
    }
    for (uint32_t i = 0; i < bone_count; ++i) {
        const int32_t parent = parents[i];
        const int32_t body = body_of_bone[i];
        const float weight = body >= 0 ? body_weight[body] : 0.0f;
        const bool parent_changed = parent >= 0 && local_scratch[parent]._pad1 != 0.0f;
        if (weight <= 0.0f && !parent_changed) {
            out_model[i] = anim_model[i];
            continue;
        }
        ages_transform local = local_scratch[i];
        if (weight > 0.0f) {
            // Against the parent's physical transform, not its blended result:
            // a partial weight then blends joint rotations and keeps the joint
            // together.
            ages_transform physical = body_model[body];
            if (parent >= 0) {
                physical = relative(physical_parent(parents, parent, body_of_bone, body_model, body_weight,
                                                    local_scratch, out_model),
                                    physical);
            }
            // Only position and rotation blend: a body's transform carries no scale.
            local.pos = dm::lerp(local.pos, physical.pos, weight);
            local.rot = nlerp(local.rot, physical.rot, weight);
        }
        ages_transform result = parent >= 0 ? dm::transform_compose(out_model[parent], local) : local;
        result._pad0 = result._pad1 = 0.0f;
        out_model[i] = result;
        local_scratch[i] = local;
        local_scratch[i]._pad1 = 1.0f;
    }
}

}  // namespace ages::physanim::epic
