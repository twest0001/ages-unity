// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Rig/IKRigProcessor.cpp, IKRigSkeleton.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <string.h>

#include "epic/rig/rig.hpp"
#include "src/util.hpp"

namespace ages {
namespace retarget {
namespace rig {

void propagate_below(Pose& pose, const anim::SkeletonView& skeleton, int32_t start)
{
    const uint32_t count = skeleton.bone_count;
    memset(pose.mark, 0, count);
    pose.mark[start] = 1;
    for (uint32_t i = uint32_t(start) + 1; i < count; ++i) {
        const int32_t parent = skeleton.parents[i];
        if (parent < 0 || !pose.mark[parent]) continue;
        pose.mark[i] = 1;
        update_global_from_local(pose, skeleton.parents, int32_t(i));
    }
}

bool build_chain(const anim::SkeletonView& skeleton, int32_t start, int32_t end, Array<int32_t>& out)
{
    out.clear();
    if (start < 0 || end < 0 || uint32_t(start) >= skeleton.bone_count || uint32_t(end) >= skeleton.bone_count)
        return false;
    if (!skeleton.is_descendant(end, start)) return false;
    for (int32_t b = end;; b = skeleton.parents[b]) {
        if (!out.push(b)) return false;
        if (b == start) break;
    }
    for (uint32_t i = 0, j = out.size() - 1; i < j; ++i, --j) {
        const int32_t swap = out[i];
        out[i] = out[j];
        out[j] = swap;
    }
    return true;
}

bool build_followers(const anim::SkeletonView& skeleton, const Array<int32_t>& chain, Array<int32_t>& out)
{
    out.clear();
    for (uint32_t i = uint32_t(chain[0]) + 1; i < skeleton.bone_count; ++i) {
        if (!skeleton.is_descendant(int32_t(i), chain[0])) continue;
        bool in_chain = false;
        for (const int32_t bone : chain) in_chain = in_chain || bone == int32_t(i);
        if (!in_chain && !out.push(int32_t(i))) return false;
    }
    return true;
}

void Processor::reset()
{
    for (uint32_t i = 0; i < solver_count_; ++i) {
        host_.destroy(solvers_[i].pbik);
        solvers_[i].~Solver();
    }
    if (solvers_) host_.free(solvers_);
    solvers_ = nullptr;
    solver_count_ = 0;
}

bool Processor::init(Host host, const Space& space, const RigDef& def)
{
    reset();
    host_ = host;
    space_ = space;
    def_ = def;
    if (def.solver_count == 0) return true;
    solvers_ = host.alloc<Solver>(def.solver_count, AGES_MEM_STATE);
    if (!solvers_) return false;
    for (uint32_t i = 0; i < def.solver_count; ++i) ::new (&solvers_[i]) Solver();
    solver_count_ = def.solver_count;
    for (uint32_t i = 0; i < def.solver_count; ++i) {
        if (!set_solver(i, def.solvers[i].kind, def.solvers[i].enabled, def.solvers[i].settings)) return false;
    }
    return true;
}

bool Processor::set_solver(uint32_t index, int32_t kind, uint32_t enabled, const void* settings)
{
    if (index >= solver_count_ || !settings) return false;
    Solver& s = solvers_[index];
    if (s.kind != 0 && s.kind != kind) return false;
    s.fbik_goals.init(host_);
    s.fbik_bones.init(host_);
    s.influences.init(host_);
    s.chain.init(host_);
    s.followers.init(host_);
    s.params.init(host_);
    s.rest_lengths.init(host_);
    s.points.init(host_);
    s.links.init(host_);
    host_.destroy(s.pbik);
    s.pbik = nullptr;
    s.kind = kind;
    s.enabled = enabled != 0;

    const auto copy = [](auto& array, const auto* data, uint32_t count) {
        if (!array.resize(count)) return false;
        if (count) memcpy(array.data(), data, size_t(count) * sizeof(*data));
        return true;
    };
    switch (kind) {
    case AGES_IK_SOLVER_FULL_BODY:
        s.settings.fbik = *static_cast<const ages_fbik_settings*>(settings);
        if (!copy(s.fbik_goals, s.settings.fbik.goals, s.settings.fbik.goal_count) ||
            !copy(s.fbik_bones, s.settings.fbik.bones, s.settings.fbik.bone_count))
            return false;
        s.settings.fbik.goals = s.fbik_goals.data();
        s.settings.fbik.bones = s.fbik_bones.data();
        break;
    case AGES_IK_SOLVER_LIMB: s.settings.limb = *static_cast<const ages_limb_solver_settings*>(settings); break;
    case AGES_IK_SOLVER_POLE: s.settings.pole = *static_cast<const ages_pole_solver_settings*>(settings); break;
    case AGES_IK_SOLVER_BODY_MOVER:
        s.settings.body_mover = *static_cast<const ages_body_mover_settings*>(settings);
        if (!copy(s.influences, s.settings.body_mover.goals, s.settings.body_mover.goal_count)) return false;
        s.settings.body_mover.goals = s.influences.data();
        break;
    case AGES_IK_SOLVER_SET_TRANSFORM:
        s.settings.set_transform = *static_cast<const ages_set_transform_settings*>(settings);
        break;
    case AGES_IK_SOLVER_STRETCH_LIMB:
        s.settings.stretch = *static_cast<const ages_stretch_limb_settings*>(settings);
        break;
    default: return false;
    }
    s.ready = init_solver(s);
    return true;  // a solver that cannot run (e.g. no goals) is skipped
}

bool Processor::init_solver(Solver& s)
{
    const SolveContext context = {space_, def_, nullptr};
    switch (s.kind) {
    case AGES_IK_SOLVER_FULL_BODY: return init_full_body(s, context, host_);
    case AGES_IK_SOLVER_LIMB: return init_limb(s, context);
    case AGES_IK_SOLVER_POLE: return init_pole(s, context);
    case AGES_IK_SOLVER_BODY_MOVER: return init_body_mover(s, context);
    case AGES_IK_SOLVER_SET_TRANSFORM: return init_set_transform(s, context);
    case AGES_IK_SOLVER_STRETCH_LIMB: return init_stretch_limb(s, context);
    default: return false;
    }
}

void Processor::solve(Pose* pose, const GoalInput* inputs, GoalState* goal_states, const Transform& world_from_model)
{
    const anim::SkeletonView& skeleton = def_.skeleton;
    for (uint32_t i = 0; i < skeleton.bone_count; ++i)
        update_local_from_global(*pose, skeleton.parents, int32_t(i));

    for (uint32_t i = 0; i < def_.goal_count; ++i) {
        const GoalInput& in = inputs[i];
        const Transform& bone = pose->global[def_.goals[i].bone];
        GoalState& out = goal_states[i];
        out.active = in.active;
        out.position = bone.t;
        out.rotation = bone.q;
        if (!in.active) continue;
        ages_vec3 position = in.position;
        if (in.position_space == AGES_IK_SPACE_ADDITIVE) position = bone.t + in.position;
        else if (in.position_space == AGES_IK_SPACE_WORLD)
            position = world_from_model.inverse_transform_position(in.position);
        ages_quat rotation = in.rotation;
        if (in.rotation_space == AGES_IK_SPACE_ADDITIVE) rotation = in.rotation * bone.q;
        else if (in.rotation_space == AGES_IK_SPACE_WORLD)
            rotation = world_from_model.inverse_transform_rotation(in.rotation);
        out.position = dmath::lerp(bone.t, position, in.position_alpha);
        out.rotation = anim::quat_slerp(bone.q, rotation, in.rotation_alpha);
    }

    const SolveContext context = {space_, def_, goal_states};
    for (uint32_t i = 0; i < solver_count_; ++i) {
        Solver& s = solvers_[i];
        if (!s.enabled || !s.ready) continue;
        switch (s.kind) {
        case AGES_IK_SOLVER_FULL_BODY: solve_full_body(s, context, *pose); break;
        case AGES_IK_SOLVER_LIMB: solve_limb(s, context, *pose); break;
        case AGES_IK_SOLVER_POLE: solve_pole(s, context, *pose); break;
        case AGES_IK_SOLVER_BODY_MOVER: solve_body_mover(s, context, *pose); break;
        case AGES_IK_SOLVER_SET_TRANSFORM: solve_set_transform(s, context, *pose); break;
        case AGES_IK_SOLVER_STRETCH_LIMB: solve_stretch_limb(s, context, *pose); break;
        default: break;
        }
    }
}

}  // namespace rig
}  // namespace retarget
}  // namespace ages
