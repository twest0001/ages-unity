// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Rig/Solvers/IKRigLimbSolver.cpp, LimbSolver.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/rig/rig.hpp"
#include "src/util.hpp"

namespace ages {
namespace retarget {
namespace rig {

using anim::quat_from_to;

namespace {

constexpr float kSmall = 1e-8f;
constexpr float kKindaSmall = 1e-4f;

ages_vec3 unit(ages_vec3 v) { return dmath::normalize(v); }

// Rotate the chain rigidly about `pivot` (the root bone's position).
void rotate_chain(Pose& pose, const LimbLink* links, uint32_t count, ages_vec3 pivot, ages_quat delta)
{
    for (uint32_t i = 0; i < count; ++i) {
        Transform& bone = pose.global[links[i].bone];
        bone.q = delta * bone.q;
        bone.t = pivot + delta * (bone.t - pivot);
    }
}

bool orient_toward_goal(Pose& pose, const LimbLink* links, uint32_t count, ages_vec3 goal, float tolerance)
{
    const ages_vec3 root = pose.global[links[0].bone].t;
    const ages_vec3 initial = unit(pose.global[links[count - 1].bone].t - root);
    const ages_vec3 target = unit(goal - root);
    if (nearly_zero(initial, kKindaSmall) || nearly_equal(initial, target, tolerance)) return false;
    const ages_quat delta = quat_from_to(initial, target);
    if (nearly_same_rotation(delta, dmath::quat_identity(), kSmall)) return false;
    rotate_chain(pose, links, count, root, delta);
    return true;
}

void solve_straight(LimbLink* links, uint32_t count, ages_vec3 goal)
{
    const ages_vec3 direction = unit(goal - links[0].location);
    for (uint32_t i = 1; i < count; ++i) links[i].location = links[i - 1].location + direction * links[i].length;
}

void solve_two_bone_limb(const Space& space, LimbLink* links, ages_vec3 target, ages_vec3 hinge_axis)
{
    const ages_vec3 hip = links[0].location;
    const ages_vec3 knee = links[1].location;
    links[2].location = target;
    const ages_vec3 hip_to_foot = target - hip;
    const float a = links[1].length;
    const float b = dmath::length(hip_to_foot);
    const float c = links[2].length;
    const float two_ab = 2.0f * a * b;
    const float cos_c = anim::absf(two_ab) > kSmall ? (a * a + b * b - c * c) / two_ab : 0.0f;
    const float angle = anim::det_acos(cos_c);
    const ages_vec3 foot_dir = anim::absf(b) > kSmall ? hip_to_foot * (1.0f / b) : ages_vec3{};
    const ages_vec3 hip_to_knee = knee - hip;
    const ages_vec3 projected = hip + foot_dir * dmath::dot(hip_to_knee, foot_dir);
    const ages_vec3 knee_offset = knee - projected;
    ages_vec3 bend = dmath::length(knee_offset) > space.cm(kKindaSmall) ? unit(knee_offset) : ages_vec3{};

    const bool has_hinge = !nearly_zero(hinge_axis, 0.0f);
    if (has_hinge && !nearly_zero(foot_dir, 0.0f) && anim::absf(a) > kSmall) {
        const float bend_dot = dmath::dot(hip_to_knee * (1.0f / a), foot_dir);
        LimbLink& link = links[1];
        if (!nearly_zero(bend, 0.0f) && bend_dot < 0.99f) {
            link.real_bend_dir = bend;
            link.base_bend_dir = unit(dmath::cross(hinge_axis, foot_dir));
        } else if (!nearly_zero(link.real_bend_dir, 0.0f)) {
            const ages_vec3 base_now = unit(dmath::cross(hinge_axis, foot_dir));
            bend = quat_from_to(link.base_bend_dir, base_now) * link.real_bend_dir;
        }
    }
    links[1].location = hip + (foot_dir * cos_c + bend * dmath::sin(angle)) * a;
}

ages_vec3 find_plane_normal(const Space& space, const LimbLink* links, uint32_t count, ages_vec3 root,
                            ages_vec3 target)
{
    const ages_vec3 x = unit(target - root);
    for (uint32_t i = 1; i < count; ++i) {
        const ages_vec3 normal = dmath::cross(x, unit(links[i].location - root));
        if (dmath::length_sq(normal) > kSmall) return unit(normal);
    }
    return space.up();
}

void constrain_forward(LimbLink* links, uint32_t count, uint32_t index, float min_angle)
{
    if (index == 0 || index >= count - 1) return;
    const LimbLink& current = links[index];
    LimbLink& parent = links[index - 1];
    const ages_vec3 child_x = unit(links[index + 1].location - current.location);
    const ages_vec3 child_y = dmath::cross(current.link_axis_z, child_x);
    const ages_vec3 parent_x = unit(parent.location - current.location);
    const float parent_cos = dmath::dot(parent_x, child_x);
    const float parent_sin = dmath::dot(parent_x, child_y);
    float s, c;
    dmath::sincos(min_angle, &s, &c);
    if (parent_sin < 0.0f || parent_cos > c) {
        if (parent_cos > 0.0f) parent.location = current.location + (child_x * c + child_y * s) * current.length;
        else parent.location = current.location - child_x * current.length;
    }
}

void constrain_backward(LimbLink* links, uint32_t count, uint32_t index, float min_angle)
{
    if (index == 0 || index >= count - 1) return;
    LimbLink& child = links[index + 1];
    const LimbLink& current = links[index];
    const ages_vec3 parent_x = unit(links[index - 1].location - current.location);
    const ages_vec3 parent_y = dmath::cross(current.link_axis_z, parent_x);
    const ages_vec3 child_x = unit(child.location - current.location);
    const float child_cos = dmath::dot(child_x, parent_x);
    const float child_sin = dmath::dot(child_x, parent_y);
    float s, c;
    dmath::sincos(min_angle, &s, &c);
    if (child_sin > 0.0f || child_cos > c) {
        if (child_cos > 0.0f) child.location = current.location + (parent_x * c - parent_y * s) * child.length;
        else child.location = current.location - parent_x * child.length;
    }
}

struct Fabrik {
    float reach_step;
    bool limit;
    float min_angle;
};

void forward_reach(LimbLink* links, uint32_t count, ages_vec3 target, const Fabrik& f)
{
    const ages_vec3 to_target = target - links[count - 1].location;
    const ages_vec3 direction = unit(to_target);
    float displacement = dmath::length(to_target);
    for (uint32_t i = count - 1; i >= 1; --i) {
        const float along = dmath::dot(links[i].location - links[count - 1].location, direction);
        if (along > 0.0f) displacement = anim::minf(displacement, along * f.reach_step);
    }
    links[count - 1].location += direction * displacement;
    for (uint32_t i = count - 2; i > 0; --i) {
        links[i].location =
            links[i + 1].location + unit(links[i].location - links[i + 1].location) * links[i + 1].length;
        if (f.limit) constrain_forward(links, count, i, f.min_angle);
    }
}

void backward_reach(LimbLink* links, uint32_t count, ages_vec3 root_target, const Fabrik& f)
{
    const ages_vec3 to_target = root_target - links[0].location;
    const ages_vec3 direction = unit(to_target);
    float displacement = dmath::length(to_target);
    for (uint32_t i = 0; i < count - 1; ++i) {
        const float along = dmath::dot(links[i].location - links[0].location, direction);
        if (along > 0.0f) displacement = anim::minf(displacement, along * f.reach_step);
    }
    links[0].location += direction * displacement;
    for (uint32_t i = 1; i < count - 1; ++i) {
        links[i].location = links[i - 1].location + unit(links[i].location - links[i - 1].location) * links[i].length;
        if (f.limit) constrain_backward(links, count, i, f.min_angle);
    }
}

// links: 3 * count (working set + two scratch copies for pull averaging).
void solve_fabrik_limb(const Space& space, LimbLink* links, uint32_t count, ages_vec3 target,
                       const ages_limb_solver_settings& settings, float precision)
{
    const Fabrik f = {settings.reach_step_alpha, settings.enable_limit != 0,
                      anim::clampf(settings.min_rotation_angle, 0.0f, 0.5f * anim::kPi)};
    precision = anim::maxf(precision, space.cm(kKindaSmall));
    const ages_vec3 root_target = links[0].location;
    float slop = dmath::distance(links[count - 1].location, target);
    if (!(slop > precision) && !f.limit) return;

    if (f.limit) {
        const ages_vec3 normal = find_plane_normal(space, links, count, root_target, target);
        for (uint32_t i = count - 2; i > 0; --i) {
            const ages_vec3 child_x = unit(links[i + 1].location - links[i].location);
            const ages_vec3 child_y = dmath::cross(normal, child_x);
            const ages_vec3 parent_x = unit(links[i - 1].location - links[i].location);
            links[i].link_axis_z = dmath::dot(parent_x, child_y) > 0.0f ? normal : -normal;
        }
    }

    const ages_vec3 end_to_target = target - links[count - 1].location;
    const ages_vec3 root_to_target = root_target - links[0].location;
    const ages_vec3 pull =
        end_to_target * settings.pull_distribution + root_to_target * (1.0f - settings.pull_distribution);
    for (uint32_t i = 0; i < count; ++i) links[i].location += pull;

    LimbLink* forward = links + count;
    LimbLink* backward = links + 2 * count;
    int32_t iteration = 1;
    const int32_t max_iterations = settings.max_iterations > 1 ? int32_t(settings.max_iterations) : 1;
    do {
        const float previous = slop;
        if (count > 3 && settings.average_pull && slop > space.cm(1.0f)) {
            for (uint32_t i = 0; i < count; ++i) forward[i] = backward[i] = links[i];
            forward_reach(forward, count, target, f);
            backward_reach(backward, count, root_target, f);
            for (uint32_t i = 0; i < count; ++i)
                links[i].location = (forward[i].location + backward[i].location) * 0.5f;
        } else {
            forward_reach(links, count, target, f);
            backward_reach(links, count, root_target, f);
        }
        slop = dmath::distance(links[count - 1].location, target) + dmath::distance(links[0].location, root_target);
        if (slop > previous) break;
    } while (slop > precision && ++iteration < max_iterations);

    if (!nearly_equal(links[0].location, root_target, space.cm(kKindaSmall)))
        backward_reach(links, count, root_target, f);
    links[count - 1].location =
        links[count - 2].location + unit(links[count - 1].location - links[count - 2].location) * links[count - 1].length;
}

// Writes the solved link positions back, rotating each parent to match.
void update_transforms(Pose& pose, const LimbLink* links, uint32_t count)
{
    for (uint32_t i = 1; i < count; ++i) {
        const Transform& bone = pose.global[links[i].bone];
        Transform& parent = pose.global[links[i - 1].bone];
        const ages_vec3 initial = unit(bone.t - parent.t);
        const ages_vec3 target = unit(links[i].location - links[i - 1].location);
        parent.q = quat_from_to(initial, target) * parent.q;
    }
    for (uint32_t i = 1; i < count; ++i) pose.global[links[i].bone].t = links[i].location;
}

bool adjust_twist(Pose& pose, const LimbLink* links, uint32_t count, ages_vec3 goal_position,
                  ages_quat goal_rotation, int32_t forward_axis)
{
    const ages_vec3 hip = pose.global[links[0].bone].t;
    const ages_vec3 z = unit(goal_position - hip);
    ages_vec3 fk = bone_axis(pose.global[links[count - 1].bone].q, forward_axis);
    ages_vec3 ik = bone_axis(goal_rotation, forward_axis);
    fk = unit(dmath::cross(dmath::cross(z, fk), z));
    ik = unit(dmath::cross(dmath::cross(z, ik), z));
    if (nearly_zero(fk, kKindaSmall) || nearly_equal(fk, ik, kKindaSmall)) return false;
    const ages_quat delta = quat_from_to(fk, ik);
    if (nearly_same_rotation(delta, dmath::quat_identity(), kSmall)) return false;
    rotate_chain(pose, links, count, hip, delta);
    return true;
}

}  // namespace

bool init_limb(Solver& s, const SolveContext& context)
{
    const ages_limb_solver_settings& settings = s.settings.limb;
    const anim::SkeletonView& skeleton = context.def.skeleton;
    if (settings.goal >= context.def.goal_count) return false;
    if (!build_chain(skeleton, settings.start_bone, settings.end_bone, s.chain) || s.chain.size() < 3) return false;
    if (!build_followers(skeleton, s.chain, s.followers) || !s.links.resize(3 * s.chain.size())) return false;
    s.limb_length = 0.0f;
    for (uint32_t i = 0; i < s.chain.size(); ++i) {
        LimbLink& link = s.links[i];
        link.bone = s.chain[i];
        link.location = skeleton.ref_model[link.bone].pos;
        if (i > 0) {
            link.length = dmath::distance(link.location, s.links[i - 1].location);
            s.limb_length += link.length;
        }
    }
    return true;
}

void solve_limb(Solver& s, const SolveContext& context, Pose& pose)
{
    const ages_limb_solver_settings& settings = s.settings.limb;
    const GoalState& goal = context.goals[settings.goal];
    if (!goal.active) return;
    const Space& space = context.space;
    const uint32_t count = s.chain.size();
    LimbLink* links = s.links.data();

    const bool oriented = orient_toward_goal(pose, links, count, goal.position, kKindaSmall);
    for (uint32_t i = 0; i < count; ++i) links[i].location = pose.global[links[i].bone].t;

    bool reached = false;
    const bool limit = settings.enable_limit != 0;
    const float precision = settings.reach_precision;
    if (limit || !nearly_equal(links[count - 1].location, goal.position, precision)) {
        if (count == 3) {
            if (dmath::distance_sq(links[0].location, goal.position) >= s.limb_length * s.limb_length)
                solve_straight(links, count, goal.position);
            else
                solve_two_bone_limb(space, links, goal.position,
                                    bone_axis(pose.global[links[0].bone].q, settings.hinge_axis));
        } else {
            solve_fabrik_limb(space, links, count, goal.position, settings, precision);
        }
        reached = true;
    }
    const bool twisted = settings.enable_twist_correction &&
                         adjust_twist(pose, links, count, goal.position, goal.rotation, settings.twist_forward_axis);
    bool modified = oriented || reached || twisted;
    Transform& end = pose.global[links[count - 1].bone];
    if (modified || !nearly_same_rotation(end.q, goal.rotation, kKindaSmall * kKindaSmall)) {
        end.q = goal.rotation;
        modified = true;
    }
    if (!modified) return;
    update_transforms(pose, links, count);
    const int32_t* parents = context.def.skeleton.parents;
    for (uint32_t i = 0; i < count; ++i) update_local_from_global(pose, parents, links[i].bone);
    for (const int32_t bone : s.followers) update_global_from_local(pose, parents, bone);
}

}  // namespace rig
}  // namespace retarget
}  // namespace ages
