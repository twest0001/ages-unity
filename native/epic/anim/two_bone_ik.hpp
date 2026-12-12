// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AnimationCore/Private/TwoBoneIK.cpp, Public/TwoBoneIK.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef AGES_EPIC_ANIM_TWO_BONE_IK_HPP
#define AGES_EPIC_ANIM_TWO_BONE_IK_HPP

#include "ages/animcore/space.hpp"

namespace ages {
namespace anim {
namespace ik {

constexpr float kIkSmall = 1e-8f;
constexpr float kIkKindaSmall = 1e-4f;

// +1 when cross products in this space come out as they do in the source engine's
// space, -1 when the host's handedness mirrors them. Use it wherever a cross product
// is used as a direction (rotation axes built from cross products need no sign).
inline float cross_sign(const Space& space)
{
    return dmath::dot(dmath::cross(space.up(), space.forward()), space.right()) < 0.0f ? -1.0f : 1.0f;
}

// Two unit axes perpendicular to unit vector v and to each other.
inline void find_best_axis_vectors(const Space& space, ages_vec3 v, ages_vec3* axis1, ages_vec3* axis2)
{
    const float nu = absf(space.vertical(v));
    const float nf = absf(dmath::dot(v, space.forward()));
    const float nr = absf(dmath::dot(v, space.right()));
    const ages_vec3 pick = (nu > nf && nu > nr) ? space.forward() : space.up();
    *axis1 = dmath::normalize(pick - v * dmath::dot(pick, v), space.forward());
    *axis2 = dmath::cross(*axis1, v) * cross_sign(space);
}

// Position-only two-bone solve. `joint_target` picks the side the joint bends to.
inline void solve_two_bone(const Space& space, ages_vec3 root, ages_vec3 joint, ages_vec3 end,
                           ages_vec3 joint_target, ages_vec3 effector, ages_vec3* out_joint,
                           ages_vec3* out_end, float upper_length, float lower_length, bool allow_stretching,
                           float start_stretch_ratio, float max_stretch_scale)
{
    (void)end;
    const ages_vec3 desired_delta = effector - root;
    float desired_length = dmath::length(desired_delta);
    float max_length = lower_length + upper_length;

    ages_vec3 desired_dir;
    if (desired_length < kIkSmall) {
        desired_length = kIkSmall;
        desired_dir = space.forward();
    } else {
        desired_dir = desired_delta * (1.0f / desired_length);
    }

    const ages_vec3 target_delta = joint_target - root;
    ages_vec3 plane_normal, bend_dir;
    if (dmath::length_sq(target_delta) < kIkKindaSmall * kIkKindaSmall) {
        bend_dir = space.right();
    } else {
        plane_normal = dmath::cross(desired_dir, target_delta);
        if (dmath::length_sq(plane_normal) < kIkKindaSmall * kIkKindaSmall * dmath::length_sq(target_delta)) {
            find_best_axis_vectors(space, desired_dir, &plane_normal, &bend_dir);
        } else {
            bend_dir = dmath::normalize(target_delta - desired_dir * dmath::dot(target_delta, desired_dir));
        }
    }

    if (allow_stretching) {
        const float scale_range = max_stretch_scale - start_stretch_ratio;
        if (scale_range > kIkSmall && max_length > kIkSmall) {
            const float reach_ratio = desired_length / max_length;
            const float scaling =
                (max_stretch_scale - 1.0f) * clampf((reach_ratio - start_stretch_ratio) / scale_range, 0.0f, 1.0f);
            if (scaling > kIkSmall) {
                lower_length *= 1.0f + scaling;
                upper_length *= 1.0f + scaling;
                max_length *= 1.0f + scaling;
            }
        }
    }

    *out_end = effector;
    *out_joint = joint;

    if (desired_length >= max_length) {
        *out_end = root + desired_dir * max_length;
        *out_joint = root + desired_dir * upper_length;
    } else {
        const float two_ab = 2.0f * upper_length * desired_length;
        const float cos_angle = two_ab != 0.0f ? (upper_length * upper_length + desired_length * desired_length -
                                                  lower_length * lower_length) /
                                                     two_ab
                                               : 0.0f;
        const bool reverse_upper = cos_angle < 0.0f;
        const float angle = det_acos(cos_angle);
        const float joint_line_dist = upper_length * dmath::sin(angle);
        const float proj_sq = upper_length * upper_length - joint_line_dist * joint_line_dist;
        float proj = proj_sq > 0.0f ? dmath::sqrt(proj_sq) : 0.0f;
        if (reverse_upper) proj = -proj;
        *out_joint = root + desired_dir * proj + bend_dir * joint_line_dist;
    }
}

// Transform form: rotates the upper and middle bones and moves joint and end.
// The end bone keeps its input rotation. All transforms are in one space.
inline void solve_two_bone(const Space& space, Transform* root, Transform* joint, Transform* end,
                           ages_vec3 joint_target, ages_vec3 effector, float upper_length, float lower_length,
                           bool allow_stretching, float start_stretch_ratio, float max_stretch_scale)
{
    const ages_vec3 root_pos = root->t, joint_pos = joint->t, end_pos = end->t;
    ages_vec3 out_joint, out_end;
    solve_two_bone(space, root_pos, joint_pos, end_pos, joint_target, effector, &out_joint, &out_end, upper_length,
                   lower_length, allow_stretching, start_stretch_ratio, max_stretch_scale);

    const ages_quat upper_delta =
        quat_from_to(dmath::normalize(joint_pos - root_pos), dmath::normalize(out_joint - root_pos));
    root->q = upper_delta * root->q;

    const ages_quat lower_delta =
        quat_from_to(dmath::normalize(end_pos - joint_pos), dmath::normalize(out_end - out_joint));
    joint->q = lower_delta * joint->q;
    joint->t = out_joint;

    end->t = out_end;
}

}  // namespace ik
}  // namespace anim
}  // namespace ages

#endif
