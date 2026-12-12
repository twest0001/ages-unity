// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/AnimationWarping/Source/Runtime/Private/BoneControllers/AnimNode_OrientationWarping.cpp,
//           Engine/Plugins/Animation/AnimationWarping/Source/Runtime/Private/BoneControllers/AnimNode_StrideWarping.cpp,
//           Engine/Source/Runtime/AnimGraphRuntime/Private/BoneControllers/BoneControllerSolvers.cpp,
//           Engine/Source/Runtime/Engine/Classes/Engine/SpringInterpolator.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "pose_warp.hpp"

#include "ages/animcore/math.hpp"
#include "ages/core/dmath.hpp"

namespace ages {
namespace motion {
namespace posewarp {

using anim::Space;
using anim::Transform;

namespace {

constexpr float kPi = anim::kPi;
constexpr float kSmall = 1.0e-4f;

float unwind(float a)
{
    if (!(a - a == 0.0f)) return 0.0f;
    const float turns = a / (2.0f * kPi);
    if (anim::absf(turns) > 1.0e6f) return 0.0f;
    a -= 2.0f * kPi * float(int64_t(turns));
    if (a > kPi) a -= 2.0f * kPi;
    if (a < -kPi) a += 2.0f * kPi;
    return a;
}

float interp_to(float current, float target, float dt, float speed)
{
    if (speed <= 0.0f) return target;
    const float distance = target - current;
    if (distance * distance < 1.0e-8f) return target;
    return current + distance * anim::clampf(dt * speed, 0.0f, 1.0f);
}

float signed_angle(ages_vec3 from, ages_vec3 to, ages_vec3 axis)
{
    const float c = dmath::dot(from, to);
    const float s = dmath::dot(dmath::cross(from, to), axis);
    return dmath::atan2(s, c);
}

ages_quat between(ages_vec3 a, ages_vec3 b, ages_vec3 fallback_axis)
{
    const ages_vec3 c = dmath::cross(a, b);
    const float w = 1.0f + dmath::dot(a, b);
    if (w < 1.0e-6f) {
        ages_vec3 side = dmath::cross(a, fallback_axis);
        if (dmath::length_sq(side) < 1.0e-6f)
            side = dmath::cross(a, ages_vec3{fallback_axis.y, fallback_axis.z, fallback_axis.x});  // AGES-AXIS-OK: any other direction
        return dmath::quat_axis_angle(dmath::normalize(side), kPi);
    }
    return dmath::quat_normalize(ages_quat{c.x, c.y, c.z, w});  // AGES-AXIS-OK: quaternion from a cross product
}

// Model transforms of the whole pose.
void to_model(const Settings& s, const int32_t* parents, const ages_transform* pose, ages_transform* model)
{
    for (uint32_t b = 0; b < s.bone_count; ++b) {
        const int32_t p = parents[b];
        model[b] = p < 0 ? pose[b] : (Transform::from(pose[b]) * Transform::from(model[p])).to_ages();
    }
}

void set_model(const int32_t* parents, uint32_t b, const Transform& m, ages_transform* pose, ages_transform* model)
{
    model[b] = m.to_ages();
    const int32_t p = parents[b];
    pose[b] = p < 0 ? model[b] : m.relative_to(Transform::from(model[p])).to_ages();
}

void rotate_bones(const Settings& s, const Space& space, const int32_t* parents, float angle, ages_transform* pose,
                  ages_transform* model)
{
    const float alpha = s.distributed_alpha;
    const float root_angle = unwind(angle * alpha);
    const float feet_angle = angle * (1.0f - alpha);
    const bool spine = s.spine_count && alpha > kSmall;
    const bool feet = s.ik_foot_count && anim::absf(1.0f - alpha) > kSmall;
    const ages_vec3 up = space.up();
    to_model(s, parents, pose, model);
    for (uint32_t b = 0; b < s.bone_count; ++b) {
        const int32_t p = parents[b];
        Transform m = p < 0 ? Transform::from(pose[b]) : Transform::from(pose[b]) * Transform::from(model[p]);
        bool changed = false;
        if (int32_t(b) == s.root_bone && anim::absf(root_angle) > kSmall) {
            m.q = dmath::quat_normalize(dmath::quat_mul(dmath::quat_axis_angle(up, root_angle), m.q));
            changed = true;
        }
        if (spine)
            for (uint32_t i = 0; i < s.spine_count; ++i)
                if (s.spine[i] == int32_t(b)) {
                    const float a = -angle * alpha * s.spine_weight[i];
                    m.q = dmath::quat_normalize(dmath::quat_mul(dmath::quat_axis_angle(up, a), m.q));
                    changed = true;
                }
        if (feet && s.ik_foot_root == int32_t(b)) {
            m.q = dmath::quat_normalize(dmath::quat_mul(dmath::quat_axis_angle(up, feet_angle), m.q));
            changed = true;
        }
        if (feet)
            for (uint32_t i = 0; i < s.ik_foot_count; ++i)
                if (s.ik_feet[i] == int32_t(b)) {
                    const ages_quat turn = dmath::quat_axis_angle(up, feet_angle);
                    if (s.ik_foot_root >= 0) {
                        // The root's turn moved it; keep its own facing.
                        m.q = dmath::quat_normalize(
                            dmath::quat_mul(dmath::quat_axis_angle(up, -feet_angle), m.q));
                    } else {
                        const ages_vec3 pivot = model[s.root_bone].pos;
                        m.t = dmath::add(pivot, dmath::quat_rotate(turn, dmath::sub(m.t, pivot)));
                    }
                    changed = true;
                }
        if (changed)
            set_model(parents, b, m, pose, model);
        else
            model[b] = m.to_ages();
    }
}

void orientation(const Settings& s, State& st, const Space& space, const int32_t* parents,
                 const ages_pose_warp_input& in, float dt, float weight, ages_transform* pose,
                 ages_transform* root_motion, ages_transform* model)
{
    const ages_vec3 up = space.up();
    float target = 0.0f;
    if (in.mode == AGES_POSE_WARP_MODE_GRAPH) {
        ages_vec3 forward = dmath::length_sq(in.locomotion_velocity) > 1.0e-8f
                                ? dmath::normalize(in.locomotion_velocity)
                                : space.forward();
        forward = dmath::normalize(space.horizontal(forward), space.forward());
        const ages_vec3 moved = space.horizontal(in.root_motion_velocity);
        if (dmath::length(moved) >= s.min_root_speed && dmath::length_sq(moved) > 0.0f) {
            const ages_vec3 previous = st.root_direction;
            ages_vec3 direction = dmath::normalize(moved, previous);
            target = signed_angle(direction, forward, up);
            if (s.locomotion_threshold > 0.0f && anim::absf(target) > s.locomotion_threshold) {
                target = unwind(target + kPi);
                direction = dmath::scale(direction, -1.0f);
            }
            st.root_direction = direction;
            if ((s.orientation_flags & AGES_ORIENT_COUNTER_COMPENSATE_BY_ROOT_MOTION) &&
                dmath::length_sq(previous) > 1.0e-8f) {
                const ages_quat turned = root_motion ? root_motion->rot : dmath::quat_identity();
                const ages_vec3 before = dmath::quat_rotate(dmath::quat_conjugate(turned), previous);
                const float change = signed_angle(direction, before, up);
                if (anim::absf(change) < s.max_compensate) {
                    st.counter_target += change;
                    const float step = interp_to(0.0f, st.counter_target, dt, s.counter_interp_speed);
                    st.angle = unwind(st.angle + step);
                    st.counter_target -= step;
                }
            }
            if (root_motion)
                root_motion->pos = dmath::quat_rotate(dmath::quat_axis_angle(up, target * weight), root_motion->pos);
        }
    } else {
        target = unwind(in.orientation_angle);
    }

    if (s.rotation_interp_speed > 0.0f && st.updated) {
        const float smooth = interp_to(st.angle, target, dt, s.rotation_interp_speed);
        st.angle = anim::clampf(smooth, st.angle - s.max_correction, st.angle + s.max_correction);
    } else {
        st.angle = target;
    }
    st.angle = anim::clampf(st.angle, -s.max_correction, s.max_correction);
    if (!(st.angle - st.angle == 0.0f)) st.angle = 0.0f;
    // 5.9 scales its state by the node's alpha here.
    st.angle *= weight;
    rotate_bones(s, space, parents, st.angle, pose, model);
}

// FRK4SpringInterpolator: critically damped, stiffness 1, stepped at 60 Hz.
void spring_update(State& st, ages_vec3 target, float dt)
{
    if (!(dt > 0.0f)) return;
    const float stiffness = 1.0f, damping = 2.0f, step_time = 1.0f / 60.0f;
    const int32_t max_steps = 4;
    auto at_target = [&]() {
        const ages_vec3 d = dmath::sub(st.spring_position, target);
        return dmath::length_sq(d) <= 1.0e-6f;
    };
    if (!st.spring_moving && at_target()) return;
    st.spring_moving = 1;
    st.spring_time = anim::minf(st.spring_time + dt, 0.1f);
    auto integrate = [&](float h) {
        const ages_vec3 p0 = st.spring_position, v0 = st.spring_velocity;
        auto accel = [&](ages_vec3 p, ages_vec3 v) {
            return dmath::sub(dmath::scale(dmath::sub(target, p), stiffness), dmath::scale(v, damping));
        };
        const ages_vec3 av = v0, aa = accel(p0, v0);
        const ages_vec3 bv = dmath::add(v0, dmath::scale(aa, 0.5f * h));
        const ages_vec3 ba = accel(dmath::add(p0, dmath::scale(av, 0.5f * h)), bv);
        const ages_vec3 cv = dmath::add(v0, dmath::scale(ba, 0.5f * h));
        const ages_vec3 ca = accel(dmath::add(p0, dmath::scale(bv, 0.5f * h)), cv);
        const ages_vec3 ev = dmath::add(v0, dmath::scale(ca, h));
        const ages_vec3 ea = accel(dmath::add(p0, dmath::scale(cv, h)), ev);
        const ages_vec3 v = dmath::add(dmath::add(av, ev), dmath::scale(dmath::add(bv, cv), 2.0f));
        const ages_vec3 a = dmath::add(dmath::add(aa, ea), dmath::scale(dmath::add(ba, ca), 2.0f));
        st.spring_position = dmath::add(p0, dmath::scale(v, h / 6.0f));
        st.spring_velocity = dmath::add(v0, dmath::scale(a, h / 6.0f));
    };
    int32_t steps = int32_t(st.spring_time / step_time);
    if (steps > max_steps) steps = max_steps;
    st.spring_time -= float(steps) * step_time;
    while (steps-- > 0) integrate(step_time);
    if (st.spring_time > 0.0f && st.spring_time < step_time) {
        integrate(st.spring_time);
        st.spring_time = 0.0f;
    }
    const float speed = dmath::length_sq(st.spring_velocity);
    if ((at_target() && speed <= 1.0e-4f) || !(speed - speed == 0.0f)) {
        st.spring_position = target;
        st.spring_velocity = ages_vec3{0.0f, 0.0f, 0.0f};
        st.spring_moving = 0;
        st.spring_time = 0.0f;
    }
}

// FIKFootPelvisPullDownSolver with its default settings. The spring runs in
// centimetres so that its tolerances keep their meaning.
ages_vec3 pelvis_pull_down(State& st, const Space& space, ages_vec3 pelvis, const float* fk_distances,
                           const ages_vec3* ik_feet, uint32_t count, float dt)
{
    const float unit = space.cm(1.0f);
    const float max_distance = space.cm(10.0f), tolerance = space.cm(0.01f);
    ages_vec3 adjusted = pelvis;
    ages_vec3 delta = {0.0f, 0.0f, 0.0f};
    for (int32_t iteration = 0; iteration < 3; ++iteration) {
        const ages_vec3 before = adjusted;
        adjusted = ages_vec3{0.0f, 0.0f, 0.0f};
        for (uint32_t i = 0; i < count; ++i) {
            const ages_vec3 toward = dmath::normalize(dmath::sub(before, ik_feet[i]));
            const ages_vec3 ideal = dmath::add(ik_feet[i], dmath::scale(toward, fk_distances[i]));
            adjusted = dmath::add(adjusted, dmath::scale(ideal, 1.0f / float(count)));
        }
        const ages_vec3 previous = delta;
        delta = dmath::sub(adjusted, pelvis);
        if (dmath::distance(previous, delta) <= tolerance) break;
    }
    spring_update(st, dmath::scale(delta, 1.0f / unit), dt);
    ages_vec3 offset = dmath::scale(st.spring_position, unit * 0.5f);
    if (dmath::length(offset) >= max_distance) offset = dmath::scale(dmath::normalize(offset), max_distance);
    return dmath::add(pelvis, offset);
}

void stride(const Settings& s, State& st, const Space& space, const int32_t* parents,
            const ages_pose_warp_input& in, float dt, float weight, ages_transform* pose,
            ages_transform* root_motion, ages_transform* model)
{
    const ages_vec3 up = space.up();
    const bool graph = in.mode == AGES_POSE_WARP_MODE_GRAPH;
    if (dmath::length_sq(st.stride_direction) < 1.0e-8f) st.stride_direction = space.forward();

    // Direction and scale.
    ages_vec3 direction = st.stride_direction;
    float scale = 1.0f;
    if (graph) {
        const float speed = dmath::length(in.root_motion_velocity);
        if (speed <= 1.0e-6f && (s.stride_flags & AGES_STRIDE_DISABLE_NO_ROOT_MOTION)) return;
        // Orientation warping turns the root motion before this.
        ages_vec3 moved = in.root_motion_velocity;
        if (s.features & AGES_POSE_WARP_ORIENTATION)
            moved = dmath::quat_rotate(dmath::quat_axis_angle(up, st.angle), moved);
        direction = dmath::normalize(moved, st.stride_direction);
        if (speed > s.min_root_speed && speed > 1.0e-6f) scale = dmath::length(in.locomotion_velocity) / speed;
    } else {
        direction = dmath::normalize(in.locomotion_velocity, space.forward());
        scale = in.stride_scale;
    }
    st.stride_direction = direction;
    if (!(scale - scale == 0.0f)) scale = 1.0f;
    scale = anim::clampf(scale, s.scale_min, s.scale_max);
    scale = anim::lerpf(1.0f, scale, weight);
    if (graph && root_motion) root_motion->pos = dmath::scale(root_motion->pos, scale);
    if (!s.leg_count) return;

    const ages_vec3 floor_normal = dmath::length_sq(in.floor_normal) > 1.0e-8f ? dmath::normalize(in.floor_normal) : up;
    const ages_vec3 gravity = dmath::scale(up, -1.0f);
    if (s.stride_flags & AGES_STRIDE_ORIENT_TO_FLOOR) {
        const ages_vec3 axis = dmath::cross(floor_normal, direction);
        direction = dmath::normalize(dmath::cross(axis, floor_normal), direction);
    }

    to_model(s, parents, pose, model);
    ages_vec3 feet[kMaxLegs];
    ages_vec3 thigh_at[kMaxLegs];
    ages_quat thigh_rotation[kMaxLegs];
    float distances[kMaxLegs];
    const ages_vec3 pelvis = model[s.pelvis].pos;
    for (uint32_t i = 0; i < s.leg_count; ++i) {
        const ages_vec3 foot = model[s.legs[i].ik_foot].pos;
        const ages_vec3 thigh = model[s.legs[i].thigh].pos;
        // Scale about the plane through the point under the thigh, across the
        // direction of travel.
        ages_vec3 under = foot;
        const float slope = dmath::dot(gravity, floor_normal);
        if (anim::absf(slope) > kSmall) {
            const float t = dmath::dot(dmath::sub(foot, thigh), floor_normal) / slope;
            under = dmath::add(thigh, dmath::scale(gravity, t));
        }
        const float ahead = dmath::dot(dmath::sub(foot, under), direction);
        const ages_vec3 origin = dmath::sub(foot, dmath::scale(direction, ahead));
        feet[i] = dmath::add(origin, dmath::scale(dmath::sub(foot, origin), scale));
        distances[i] = dmath::distance(model[s.legs[i].foot].pos, pelvis);
    }

    ages_vec3 new_pelvis = pelvis_pull_down(st, space, pelvis, distances, feet, s.leg_count, dt);
    new_pelvis = dmath::lerp(pelvis, new_pelvis, weight);
    const ages_vec3 offset = dmath::sub(new_pelvis, pelvis);

    for (uint32_t i = 0; i < s.leg_count; ++i) {
        const ages_vec3 thigh = model[s.legs[i].thigh].pos;
        const ages_vec3 fk_foot = model[s.legs[i].foot].pos;
        thigh_at[i] = dmath::add(thigh, offset);
        thigh_rotation[i] = model[s.legs[i].thigh].rot;
        if (s.stride_flags & AGES_STRIDE_COMPENSATE_IK_BY_THIGH) {
            const ages_vec3 initial = dmath::normalize(dmath::sub(fk_foot, thigh));
            const ages_vec3 wanted = dmath::normalize(dmath::sub(feet[i], thigh_at[i]));
            ages_quat turn = between(initial, wanted, up);
            turn = anim::quat_nlerp(dmath::quat_identity(), turn, weight);
            thigh_rotation[i] = dmath::quat_normalize(dmath::quat_mul(turn, thigh_rotation[i]));
            if (s.stride_flags & AGES_STRIDE_CLAMP_IK_BY_FK) {
                const float leg = dmath::distance(fk_foot, thigh);
                if (dmath::distance(feet[i], thigh_at[i]) > leg)
                    feet[i] = dmath::add(thigh_at[i], dmath::scale(wanted, leg));
            }
        }
    }

    // Write the pelvis, thighs and IK feet; everything else follows its parent.
    const bool thighs = (s.stride_flags & AGES_STRIDE_COMPENSATE_IK_BY_THIGH) != 0;
    ages_transform foot_before[kMaxLegs];
    for (uint32_t i = 0; i < s.leg_count; ++i) foot_before[i] = model[s.legs[i].ik_foot];
    for (uint32_t b = 0; b < s.bone_count; ++b) {
        const int32_t p = parents[b];
        Transform m = p < 0 ? Transform::from(pose[b]) : Transform::from(pose[b]) * Transform::from(model[p]);
        bool changed = false;
        if (int32_t(b) == s.pelvis) {
            m.t = new_pelvis;
            changed = true;
        }
        for (uint32_t i = 0; i < s.leg_count; ++i) {
            if (thighs && s.legs[i].thigh == int32_t(b)) {
                m.t = thigh_at[i];
                m.q = thigh_rotation[i];
                changed = true;
            }
            if (s.legs[i].ik_foot == int32_t(b)) {
                m = Transform::from(foot_before[i]);
                m.t = dmath::lerp(m.t, feet[i], weight);
                changed = true;
            }
        }
        if (changed)
            set_model(parents, b, m, pose, model);
        else
            model[b] = m.to_ages();
    }
}

}  // namespace

void spine_weights(const int32_t* parents, Settings& s)
{
    // Parents come before children in a skeleton, so index order sorts them.
    for (uint32_t i = 1; i < s.spine_count; ++i)
        for (uint32_t k = i; k && s.spine[k] < s.spine[k - 1]; --k) {
            const int32_t t = s.spine[k];
            s.spine[k] = s.spine[k - 1];
            s.spine[k - 1] = t;
        }
    for (uint32_t i = 0; i < s.spine_count; ++i) s.spine_weight[i] = 0.0f;
    for (uint32_t i = s.spine_count; i-- > 0;) {
        if (s.spine_weight[i] != 0.0f) continue;
        uint32_t share[kMaxSpine];
        uint32_t n = 0;
        float taken = 0.0f;
        share[n++] = i;
        for (uint32_t k = 0; k < i; ++k) {
            bool above = false;
            for (int32_t p = parents[s.spine[i]]; p >= 0 && !above; p = parents[p]) above = p == s.spine[k];
            if (!above) continue;
            if (s.spine_weight[k] > 0.0f)
                taken += s.spine_weight[k];
            else
                share[n++] = k;
        }
        for (uint32_t k = 0; k < n; ++k) s.spine_weight[share[k]] = (1.0f - taken) / float(n);
    }
}

void evaluate(const Settings& s, State& state, const Space& space, const int32_t* parents,
              const ages_pose_warp_input& in, float dt, ages_transform* pose, ages_transform* root_motion,
              ages_transform* model)
{
    const float weight = anim::clampf(in.weight - in.weight == 0.0f ? in.weight : 0.0f, 0.0f, 1.0f);
    if (s.features & AGES_POSE_WARP_ORIENTATION)
        orientation(s, state, space, parents, in, dt, weight, pose, root_motion, model);
    if ((s.features & AGES_POSE_WARP_STRIDE) && weight > 0.0f)
        stride(s, state, space, parents, in, dt, weight, pose, root_motion, model);
    state.updated = 1;
}

}  // namespace posewarp
}  // namespace motion
}  // namespace ages
