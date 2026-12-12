// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Rig/Solvers/IKRigPoleSolver.cpp, IKRigBodyMoverSolver.cpp, IKRigSetTransform.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/rig/rig.hpp"
#include "src/util.hpp"

namespace ages {
namespace retarget {
namespace rig {

namespace {
constexpr float kKindaSmall = 1e-4f;
}

bool init_pole(Solver& s, const SolveContext& context)
{
    const ages_pole_solver_settings& settings = s.settings.pole;
    const anim::SkeletonView& skeleton = context.def.skeleton;
    if (settings.aim_at_goal >= context.def.goal_count) return false;
    if (!build_chain(skeleton, settings.start_bone, settings.end_bone, s.chain) || s.chain.size() < 3) return false;
    return build_followers(skeleton, s.chain, s.followers);
}

// Rotates the limb about the root-to-end line so the knee faces the goal.
void solve_pole(Solver& s, const SolveContext& context, Pose& pose)
{
    const ages_pole_solver_settings& settings = s.settings.pole;
    const GoalState& goal = context.goals[settings.aim_at_goal];
    if (!goal.active || !(settings.alpha > kKindaSmall)) return;

    const ages_vec3 root = pose.global[s.chain[0]].t;
    const ages_vec3 knee = pose.global[s.chain[1]].t;
    const ages_vec3 end = pose.global[s.chain.back()].t;
    const ages_vec3 root_to_end = dmath::normalize(end - root);
    const ages_vec3 root_to_knee = dmath::normalize(knee - root);
    const ages_vec3 root_to_pole = dmath::normalize(goal.position - root);
    if (nearly_zero(root_to_end, kKindaSmall) || nearly_zero(root_to_knee, kKindaSmall) ||
        nearly_zero(root_to_pole, kKindaSmall))
        return;
    const ages_vec3 current = dmath::normalize(dmath::cross(root_to_end, root_to_knee));
    const ages_vec3 target = dmath::normalize(dmath::cross(root_to_end, root_to_pole));
    if (nearly_zero(current, kKindaSmall) || nearly_equal(current, target, kKindaSmall)) return;
    const ages_quat delta = anim::quat_from_to(current, target);

    for (uint32_t i = 0; i + 1 < s.chain.size(); ++i) {
        Transform& bone = pose.global[s.chain[i]];
        bone.q = anim::quat_slerp(bone.q, delta * bone.q, settings.alpha);
        bone.t = dmath::lerp(bone.t, root + delta * (bone.t - root), settings.alpha);
    }
    for (const int32_t bone : s.followers) update_global_from_local(pose, context.def.skeleton.parents, bone);
}

bool init_body_mover(Solver& s, const SolveContext& context)
{
    const ages_body_mover_settings& settings = s.settings.body_mover;
    if (settings.start_bone < 0 || uint32_t(settings.start_bone) >= context.def.skeleton.bone_count) return false;
    if (s.influences.empty()) return false;
    for (const ages_goal_influence& g : s.influences)
        if (g.goal >= context.def.goal_count) return false;
    return s.points.resize(2 * s.influences.size());
}

// Moves and rotates one bone by the best-fit motion of the goals.
void solve_body_mover(Solver& s, const SolveContext& context, Pose& pose)
{
    const ages_body_mover_settings& settings = s.settings.body_mover;
    const uint32_t count = s.influences.size();
    ages_vec3* initial = s.points.data();
    ages_vec3* current = initial + count;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_goal_influence& g = s.influences[i];
        initial[i] = pose.global[context.def.goals[g.goal].bone].t;
        const GoalState& goal = context.goals[g.goal];
        current[i] = goal.active ? dmath::lerp(initial[i], goal.position, g.influence) : initial[i];
    }
    ages_vec3 initial_centroid, current_centroid;
    const ages_quat rotation =
        pbik::rotation_from_deformed_points(initial, current, count, &initial_centroid, &current_centroid);

    const Space& space = context.space;
    const ages_vec3 offset = current_centroid - initial_centroid;
    float weight[3];
    for (int32_t axis = 0; axis < 3; ++axis)
        weight[axis] = space.component(offset, axis) > 0.0f ? settings.position_alpha_positive[axis]
                                                            : settings.position_alpha_negative[axis];
    Transform& body = pose.global[settings.start_bone];
    body.t += scale_space_axes(space, offset, weight) * settings.position_alpha;
    const ages_quat scaled = pbik::scale_rotation_axes(space, rotation, settings.rotation_axis_alpha);
    body.q = anim::quat_nlerp(dmath::quat_identity(), scaled, settings.rotation_alpha) * body.q;
    propagate_below(pose, context.def.skeleton, settings.start_bone);
}

bool init_set_transform(Solver& s, const SolveContext& context)
{
    const ages_set_transform_settings& settings = s.settings.set_transform;
    return settings.goal < context.def.goal_count && settings.bone >= 0 &&
           uint32_t(settings.bone) < context.def.skeleton.bone_count;
}

void solve_set_transform(Solver& s, const SolveContext& context, Pose& pose)
{
    const ages_set_transform_settings& settings = s.settings.set_transform;
    const GoalState& goal = context.goals[settings.goal];
    if (!goal.active || !(settings.alpha > kKindaSmall)) return;
    const bool position = settings.position_alpha > kKindaSmall;
    const bool rotation = settings.rotation_alpha > kKindaSmall;
    if (!position && !rotation) return;
    Transform& bone = pose.global[settings.bone];
    if (position) bone.t = dmath::lerp(bone.t, goal.position, settings.position_alpha * settings.alpha);
    if (rotation) bone.q = anim::quat_slerp(bone.q, goal.rotation, settings.rotation_alpha * settings.alpha);
    if (settings.propagate_to_children) propagate_below(pose, context.def.skeleton, settings.bone);
}

}  // namespace rig
}  // namespace retarget
}  // namespace ages
