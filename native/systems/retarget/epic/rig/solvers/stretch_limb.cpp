// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Rig/Solvers/IKRigStretchLimb.cpp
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

constexpr float kKindaSmall = 1e-4f;

ages_quat between_vectors(ages_vec3 a, ages_vec3 b)
{
    return quat_from_to(dmath::normalize(a), dmath::normalize(b));
}

// Move the interior bones along the new root-to-end vector, keeping their offset
// from the line.
void apply_parallel_offset(Solver& s, Pose& pose, ages_vec3 start, ages_vec3 new_vector, ages_vec3 current_vector,
                           float tolerance)
{
    if (anim::absf(dmath::length(current_vector) - dmath::length(new_vector)) <= tolerance) return;
    for (uint32_t i = 1; i < s.chain.size(); ++i) {
        Transform& bone = pose.global[s.chain[i]];
        const ages_vec3 off_line = bone.t - (start + current_vector * s.params[i]);
        bone.t = start + new_vector * s.params[i] + off_line;
    }
}

void fabrik_forward(const Solver& s, ages_vec3 start, ages_vec3* positions, float tolerance)
{
    positions[0] = start;
    for (uint32_t i = 1; i < s.chain.size(); ++i) {
        const ages_vec3 to_child = positions[i] - positions[i - 1];
        const float length = dmath::length(to_child);
        if (length < tolerance) continue;
        positions[i] = positions[i - 1] + to_child * (s.rest_lengths[i] / length);
    }
}

void fabrik_backward(const Solver& s, ages_vec3 end, ages_vec3* positions, float tolerance)
{
    positions[s.chain.size() - 1] = end;
    for (uint32_t i = s.chain.size() - 1; i-- > 0;) {
        const ages_vec3 to_parent = positions[i] - positions[i + 1];
        const float length = dmath::length(to_parent);
        if (length < tolerance) continue;
        positions[i] = positions[i + 1] + to_parent * (s.rest_lengths[i + 1] / length);
    }
}

}  // namespace

bool init_stretch_limb(Solver& s, const SolveContext& context)
{
    const ages_stretch_limb_settings& settings = s.settings.stretch;
    const anim::SkeletonView& skeleton = context.def.skeleton;
    if (settings.goal >= context.def.goal_count) return false;
    if (!build_chain(skeleton, settings.start_bone, settings.end_bone, s.chain) || s.chain.size() < 2) return false;
    if (!build_followers(skeleton, s.chain, s.followers)) return false;
    const uint32_t count = s.chain.size();
    if (!s.params.resize(count) || !s.rest_lengths.resize(count) || !s.points.resize(3 * count)) return false;

    const ages_vec3 start = skeleton.ref_model[s.chain[0]].pos;
    const ages_vec3 pole = skeleton.ref_model[s.chain.back()].pos - start;
    const float min_sq = context.space.cm(kKindaSmall) * context.space.cm(kKindaSmall);
    const float pole_sq = anim::maxf(min_sq, dmath::length_sq(pole));
    s.limb_length = 0.0f;
    for (uint32_t i = 0; i < count; ++i) {
        const int32_t bone = s.chain[i];
        const ages_vec3 position = skeleton.ref_model[bone].pos;
        s.params[i] = dmath::dot(position - start, pole) / pole_sq;
        const int32_t parent = skeleton.parents[bone];
        s.rest_lengths[i] = parent < 0 ? dmath::length(position)
                                       : dmath::distance(position, skeleton.ref_model[parent].pos);
        s.limb_length += s.rest_lengths[i];
    }
    return true;
}

void solve_stretch_limb(Solver& s, const SolveContext& context, Pose& pose)
{
    const ages_stretch_limb_settings& settings = s.settings.stretch;
    const GoalState& goal = context.goals[settings.goal];
    if (!goal.active) return;
    const Space& space = context.space;
    const uint32_t count = s.chain.size();
    const float tolerance = space.cm(kKindaSmall);
    const float rest_total = s.limb_length;
    const int32_t first = s.chain[0];
    const int32_t last = s.chain.back();
    const bool stretching = settings.enable_stretching != 0;

    // Aim the chain at the goal.
    if (settings.rotation_mode == AGES_STRETCH_ROTATE_ORIENT_TO_GOAL) {
        const ages_vec3 origin = pose.global[first].t;
        const ages_quat delta = between_vectors(pose.global[last].t - origin, goal.position - origin);
        for (const int32_t bone : s.chain) {
            Transform& t = pose.global[bone];
            t.t = origin + delta * (t.t - origin);
            t.q = delta * t.q;
        }
    }
    ages_vec3* original = s.points.data();
    for (uint32_t i = 0; i < count; ++i) original[i] = pose.global[s.chain[i]].t;

    // Squash or stretch along the chain.
    ages_vec3 start = pose.global[first].t;
    ages_vec3 current = pose.global[last].t - start;
    ages_vec3 wanted = goal.position - start;
    if (stretching) wanted = clamp_length(wanted, rest_total * settings.stretch_start_percent);
    apply_parallel_offset(s, pose, start, wanted, current, tolerance);

    // Squash perpendicular: bulge the bend when the limb is compressed.
    const ages_vec3 rest_pole =
        context.def.skeleton.ref_model[last].pos - context.def.skeleton.ref_model[first].pos;
    const float rest_pole_sq = anim::maxf(tolerance * tolerance, dmath::length_sq(rest_pole));
    if (count >= 3 && settings.squash_mode != AGES_STRETCH_SQUASH_NONE &&
        anim::absf(settings.squash_strength) > 0.0f) {
        start = pose.global[first].t;
        const ages_vec3 pole = pose.global[last].t - start;
        const float pole_sq = anim::maxf(space.cm(0.1f) * space.cm(0.1f), dmath::length_sq(pole));
        if (pole_sq < rest_pole_sq) {
            const ages_vec3 direction = dmath::normalize(pole);
            const float ratio = 1.0f - pole_sq / rest_pole_sq;
            const bool authored = !nearly_zero(settings.squash_direction, 0.0f);
            // Directions are taken before any bone moves.
            ages_vec3* bend = s.points.data() + count;
            for (uint32_t i = 1; i + 1 < count; ++i) {
                const Transform& bone = pose.global[s.chain[i]];
                if (authored) {
                    bend[i] = bone.q * settings.squash_direction;
                } else {
                    const float t = dmath::dot(bone.t - start, direction);
                    bend[i] = dmath::normalize(bone.t - (start + direction * t));
                }
            }
            for (uint32_t i = 1; i + 1 < count; ++i) {
                float falloff = 1.0f;
                if (settings.squash_mode == AGES_STRETCH_SQUASH_BULGE) {
                    const float t = anim::saturate(s.params[i]);
                    falloff = 2.0f * dmath::sqrt(t * (1.0f - t));
                }
                pose.global[s.chain[i]].t += bend[i] * (settings.squash_strength * falloff * ratio);
            }
        }
    }

    // Restore segment lengths.
    if (count >= 3 && settings.iterations > 0) {
        const ages_vec3 anchor = pose.global[first].t;
        ages_vec3 target = goal.position;
        if (stretching) target = anchor + clamp_length(target - anchor, rest_total * settings.stretch_start_percent);
        ages_vec3* positions = s.points.data() + 2 * count;
        for (uint32_t i = 0; i < count; ++i) positions[i] = pose.global[s.chain[i]].t;
        const uint32_t iterations = settings.iterations < 1000u ? settings.iterations : 1000u;
        for (uint32_t i = 0; i < iterations; ++i) {
            fabrik_forward(s, anchor, positions, tolerance);
            fabrik_backward(s, target, positions, tolerance);
        }
        fabrik_forward(s, anchor, positions, tolerance);
        for (uint32_t i = 1; i < count; ++i) pose.global[s.chain[i]].t = positions[i];
    }

    // Final stretch to reach the goal.
    if (stretching) {
        start = pose.global[first].t;
        current = pose.global[last].t - start;
        wanted = goal.position - start;
        if (settings.max_stretch_distance >= 0.0f)
            wanted = clamp_length(wanted, rest_total + settings.max_stretch_distance);
        apply_parallel_offset(s, pose, start, wanted, current, tolerance);
    }

    for (uint32_t i = 0; i + 1 < count; ++i) {
        Transform& bone = pose.global[s.chain[i]];
        bone.q = between_vectors(original[i + 1] - original[i], pose.global[s.chain[i + 1]].t - bone.t) * bone.q;
    }
    Transform& end = pose.global[last];
    end.q = anim::quat_nlerp(end.q, goal.rotation, settings.rotate_end_bone_with_goal);

    const int32_t* parents = context.def.skeleton.parents;
    for (const int32_t bone : s.chain) update_local_from_global(pose, parents, bone);
    for (const int32_t bone : s.followers) update_global_from_local(pose, parents, bone);
}

}  // namespace rig
}  // namespace retarget
}  // namespace ages
