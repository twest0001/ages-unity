// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AnimationCore/Private/TwoBoneIK.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// From AnimationCore::SolveTwoBoneIK (joint placement). Changed: float; no
// stretching; the solved joint positions are turned back into local rotations
// here. look_at is a plain aim with an angle limit.
#include "ages/epic/skeletal_control.hpp"

#include "ages/animcore/math.hpp"
#include "ages/animcore/transform.hpp"

namespace ages {
namespace animgraph {
namespace {

using anim::Transform;
using namespace anim::ops;

constexpr float kShort = 1e-4f;

Transform model_of(const int32_t* parents, const ages_transform* pose, int32_t bone)
{
    Transform t = Transform::from(pose[bone]);
    for (int32_t p = parents[bone]; p >= 0; p = parents[p]) t = t * Transform::from(pose[p]);
    return t;
}

// Where the middle joint goes. Returns false if the problem is degenerate.
bool solve_joint(ages_vec3 root, ages_vec3 joint, ages_vec3 pole, ages_vec3 effector, float upper, float lower,
                 ages_vec3* out_joint, ages_vec3* out_end)
{
    const ages_vec3 delta = effector - root;
    float length = dmath::length(delta);
    if (length < kShort || upper < kShort || lower < kShort) return false;
    const ages_vec3 dir = delta * (1.0f / length);

    // Bend direction: the pole's part across `dir`, else the current joint's.
    ages_vec3 bend = (pole - root) - dir * dmath::dot(pole - root, dir);
    if (dmath::length(bend) < kShort) bend = (joint - root) - dir * dmath::dot(joint - root, dir);
    if (dmath::length(bend) < kShort) bend = dmath::cross(dir, ages_vec3{1.0f, 0.0f, 0.0f});  // AGES-AXIS-OK: arbitrary bend axis when the pole is parallel
    if (dmath::length(bend) < kShort) bend = dmath::cross(dir, ages_vec3{0.0f, 1.0f, 0.0f});  // AGES-AXIS-OK: arbitrary bend axis when the pole is parallel
    bend = dmath::normalize(bend);

    const float reach = upper + lower;
    if (length >= reach) {
        *out_joint = root + dir * upper;
        *out_end = root + dir * reach;
        return true;
    }
    const float cos_angle = anim::clampf((upper * upper + length * length - lower * lower) / (2.0f * upper * length),
                                         -1.0f, 1.0f);
    const float sin_angle = dmath::sqrt(anim::maxf(0.0f, 1.0f - cos_angle * cos_angle));
    *out_joint = root + dir * (upper * cos_angle) + bend * (upper * sin_angle);
    *out_end = effector;
    return true;
}

void set_local_rotation(ages_transform* pose, int32_t bone, ages_quat rotation, float alpha)
{
    pose[bone].rot = anim::quat_nlerp(pose[bone].rot, anim::quat_normalize(rotation), alpha);
}

}  // namespace

void two_bone_ik(const int32_t* parents, ages_transform* pose, int32_t tip, ages_vec3 target, ages_vec3 pole,
                 float alpha)
{
    const int32_t mid = tip >= 0 ? parents[tip] : -1;
    const int32_t top = mid >= 0 ? parents[mid] : -1;
    if (top < 0 || !(alpha > 0.0f)) return;
    const Transform top_model = model_of(parents, pose, top);
    const Transform mid_model = Transform::from(pose[mid]) * top_model;
    const Transform tip_model = Transform::from(pose[tip]) * mid_model;

    ages_vec3 joint, end;
    if (!solve_joint(top_model.t, mid_model.t, pole, target, dmath::length(mid_model.t - top_model.t),
                     dmath::length(tip_model.t - mid_model.t), &joint, &end))
        return;
    const ages_quat swing_top = anim::quat_from_to(dmath::normalize(mid_model.t - top_model.t),
                                                   dmath::normalize(joint - top_model.t));
    const ages_quat top_new = swing_top * top_model.q;
    const ages_quat swing_mid = anim::quat_from_to(dmath::normalize(swing_top * (tip_model.t - mid_model.t)),
                                                   dmath::normalize(end - joint));
    const ages_quat mid_new = swing_mid * (swing_top * mid_model.q);

    const ages_quat parent_q = parents[top] >= 0 ? model_of(parents, pose, parents[top]).q : anim::quat_identity();
    set_local_rotation(pose, top, anim::quat_inverse(parent_q) * top_new, alpha);
    set_local_rotation(pose, mid, anim::quat_inverse(top_new) * mid_new, alpha);
    set_local_rotation(pose, tip, anim::quat_inverse(mid_new) * tip_model.q, alpha);
}

void look_at(const int32_t* parents, ages_transform* pose, int32_t bone, ages_vec3 target, ages_vec3 aim_axis,
             float clamp_radians, float alpha)
{
    if (bone < 0 || !(alpha > 0.0f) || dmath::length(aim_axis) < kShort) return;
    const Transform model = model_of(parents, pose, bone);
    const ages_vec3 to = target - model.t;
    if (dmath::length(to) < kShort) return;
    ages_quat turn = anim::quat_from_to(dmath::normalize(model.q * aim_axis), dmath::normalize(to));
    if (clamp_radians > 0.0f) {
        ages_vec3 axis;
        float angle = 0.0f;
        anim::quat_to_axis_angle(turn, &axis, &angle);
        if (angle > clamp_radians) turn = anim::quat_from_rotation_vector(axis * clamp_radians);
    }
    const ages_quat parent_q = parents[bone] >= 0 ? model_of(parents, pose, parents[bone]).q : anim::quat_identity();
    set_local_rotation(pose, bone, anim::quat_inverse(parent_q) * (turn * model.q), alpha);
}

}  // namespace animgraph
}  // namespace ages
