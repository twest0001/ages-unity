// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Rig/Solvers/IKRigFullBodyIK.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/rig/rig.hpp"
#include "src/util.hpp"

namespace ages {
namespace retarget {
namespace rig {

// Excluded bones are skipped in the solver's hierarchy.
static int32_t parent_not_excluded(const RigDef& def, int32_t bone)
{
    int32_t parent = def.skeleton.parents[bone];
    for (uint32_t guard = 0; parent >= 0 && guard < def.excluded_count + 1; ++guard) {
        bool excluded = false;
        for (uint32_t i = 0; i < def.excluded_count; ++i) excluded = excluded || def.excluded[i] == parent;
        if (!excluded) break;
        parent = def.skeleton.parents[parent];
    }
    return parent;
}

static pbik::BoneSettings bone_settings(const ages_fbik_bone_settings& in)
{
    pbik::BoneSettings out;
    out.rotation_stiffness = in.rotation_stiffness;
    out.position_stiffness = in.position_stiffness;
    for (int i = 0; i < 3; ++i) {
        out.limit_type[i] = in.limit_type[i];
        out.limit_min[i] = in.limit_min[i];
        out.limit_max[i] = in.limit_max[i];
        out.preferred_angles[i] = in.preferred_angles[i];
    }
    out.use_preferred_angles = in.use_preferred_angles;
    return out;
}

bool init_full_body(Solver& s, const SolveContext& context, Host host)
{
    const ages_fbik_settings& settings = s.settings.fbik;
    const RigDef& def = context.def;
    const anim::SkeletonView& skeleton = def.skeleton;
    if (settings.root_bone < 0 || uint32_t(settings.root_bone) >= skeleton.bone_count) return false;
    if (s.fbik_goals.empty() || s.fbik_goals.size() > AGES_RETARGET_MAX_GOALS) return false;

    s.pbik = host.create<pbik::Solver>();
    if (!s.pbik) return false;
    s.pbik->set_host(host, context.space);
    for (uint32_t i = 0; i < skeleton.bone_count; ++i) {
        const ages_transform& ref = skeleton.ref_model[i];
        if (s.pbik->add_bone(parent_not_excluded(def, int32_t(i)), ref.pos, ref.rot,
                             int32_t(i) == settings.root_bone) < 0)
            return false;
    }
    uint32_t effectors = 0;
    for (uint32_t i = 0; i < s.fbik_goals.size(); ++i) {
        s.effector_of_goal[i] = -1;
        if (s.fbik_goals[i].goal >= def.goal_count) continue;
        const int32_t bone = def.goals[s.fbik_goals[i].goal].bone;
        // An effector must be on or below the solver root.
        if (!skeleton.is_descendant(bone, settings.root_bone)) continue;
        s.effector_of_goal[i] = s.pbik->add_effector(bone);
        if (s.effector_of_goal[i] >= 0) ++effectors;
    }
    if (effectors == 0 || !s.pbik->init()) return false;
    for (const ages_fbik_bone_settings& bone : s.fbik_bones) s.pbik->set_bone_settings(bone.bone, bone_settings(bone));
    return true;
}

void solve_full_body(Solver& s, const SolveContext& context, Pose& pose)
{
    const ages_fbik_settings& settings = s.settings.fbik;
    pbik::Solver& solver = *s.pbik;
    const uint32_t count = context.def.skeleton.bone_count;
    for (uint32_t i = 0; i < count; ++i) solver.set_bone_transform(int32_t(i), pose.global[i].t, pose.global[i].q);
    for (const ages_fbik_bone_settings& bone : s.fbik_bones) solver.set_bone_settings(bone.bone, bone_settings(bone));

    for (uint32_t i = 0; i < s.fbik_goals.size(); ++i) {
        const int32_t effector = s.effector_of_goal[i];
        if (effector < 0) continue;
        const ages_fbik_goal_settings& goal_settings = s.fbik_goals[i];
        const GoalState& goal = context.goals[goal_settings.goal];
        pbik::EffectorSettings e;  // the rig applies the goal alphas itself
        e.strength_alpha = goal_settings.strength_alpha;
        e.chain_depth = goal_settings.chain_depth;
        e.pull_chain_alpha = goal_settings.pull_chain_alpha;
        e.pin_rotation = goal_settings.pin_rotation;
        solver.set_effector_goal(effector, goal.position, goal.rotation, e);
    }

    pbik::SolverSettings out;
    out.iterations = settings.iterations < 1000u ? int32_t(settings.iterations) : 1000;
    out.sub_iterations = settings.sub_iterations < 1000u ? int32_t(settings.sub_iterations) : 1000;
    out.mass_multiplier = settings.mass_multiplier;
    out.allow_stretch = settings.allow_stretch != 0;
    out.root_behavior = settings.root_behavior;
    out.prepull_rotation_alpha = settings.prepull_rotation_alpha;
    out.prepull_position_alpha = settings.prepull_position_alpha;
    for (int i = 0; i < 3; ++i) {
        out.prepull_rotation_axis_alpha[i] = settings.prepull_rotation_axis_alpha[i];
        out.prepull_position_axis_alpha[i] = settings.prepull_position_axis_alpha[i];
    }
    out.pull_chain_alpha = settings.pull_chain_alpha;
    out.max_angle = settings.max_angle;
    out.over_relaxation = settings.over_relaxation;
    solver.solve(out);

    for (uint32_t i = 0; i < count; ++i) solver.get_bone_transform(int32_t(i), &pose.global[i].t, &pose.global[i].q);
}

}  // namespace rig
}  // namespace retarget
}  // namespace ages
