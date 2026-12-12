// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/RetargetOps/StrideWarpingOp.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: up and forward are the host's; a direction taken from a single bone
// follows that bone's rotation from rest (current * inverse rest).

#include "epic/pbik/solver.hpp"
#include "epic/retarget/ops/ops.hpp"

namespace ages {
namespace retarget {
namespace rt {

namespace {

struct Warped {
    int32_t goal;
    ages_vec3 rest;  // the goal bone on the target retarget pose
    float alpha;
};

struct StrideData {
    const IkTarget* target = nullptr;
    const ages_rt_stride_warping_settings* settings = nullptr;
    int32_t direction_chain = -1;  // target-rig chain
    Array<Warped> goals;
    Array<ages_vec3> rest_points, points;  // scratch for the goal direction
};

bool stride_create(Host host, Context& c, const OpDef& def, const IkTarget* parent, void** data)
{
    StrideData* d = host.create<StrideData>();
    if (!d) return false;
    *data = d;
    d->target = parent;
    d->settings = static_cast<const ages_rt_stride_warping_settings*>(def.settings);
    d->direction_chain = def.extra_count ? def.extra[0] : -1;
    d->goals.init(host, AGES_MEM_STATE);
    d->rest_points.init(host, AGES_MEM_STATE);
    d->points.init(host, AGES_MEM_STATE);
    if (!parent) return false;
    const auto* items = static_cast<const ages_rt_stride_chain*>(def.items);
    for (uint32_t i = 0; i < parent->rig->chain_count; ++i) {
        const int32_t goal = parent->rig->chains[i].goal;
        const int32_t target = parent->target_chain[i];
        if (goal < 0 || target < 0) continue;
        float alpha = 1.0f;
        bool enabled = true;
        for (uint32_t k = 0; k < def.item_count; ++k)
            if (def.item_chains[k] == target) {
                enabled = items[k].enabled != 0;
                alpha = items[k].alpha;
            }
        if (!enabled) continue;
        const ages_vec3 rest = c.target.ref_global[parent->rig->goals[goal].bone].t;
        if (!d->goals.push({goal, rest, alpha})) return false;
    }
    if (!d->rest_points.resize(d->goals.size()) || !d->points.resize(d->goals.size())) return false;
    return d->goals.size() != 0;
}

void stride_destroy(Host host, void* data) { host.destroy(static_cast<StrideData*>(data)); }

// The yaw that takes one direction onto another, ignoring their heights.
ages_quat horizontal_turn(const Space& space, ages_vec3 from, ages_vec3 to)
{
    return anim::quat_from_to(dmath::normalize(space.horizontal(from)), dmath::normalize(space.horizontal(to)));
}

// Where the body is and how it has turned since the retarget pose.
bool body_frame(Context& c, StrideData& d, ages_vec3* rest_centre, ages_vec3* centre, ages_quat* turn)
{
    switch (d.settings->direction_source) {
    case AGES_RT_WARP_DIR_GOALS: {
        for (uint32_t i = 0; i < d.goals.size(); ++i) {
            d.rest_points[i] = c.space.horizontal(d.goals[i].rest);
            d.points[i] = c.space.horizontal(d.target->goals[d.goals[i].goal].position);
        }
        *turn = pbik::rotation_from_deformed_points(d.rest_points.data(), d.points.data(), d.goals.size(),
                                                    rest_centre, centre);
        return true;
    }
    case AGES_RT_WARP_DIR_CHAIN: {
        if (d.direction_chain < 0) return false;
        const ResolvedChain& chain = c.target.chains.chains[d.direction_chain];
        if (chain.count == 0) return false;
        ages_vec3 rest_sum = {}, sum = {};
        for (uint32_t i = 0; i < chain.count; ++i) {
            rest_sum += c.target.chains.ref_global[chain.first + i].t;
            sum += c.out[c.target.chains.bones[chain.first + i]].t;
        }
        const float inverse = 1.0f / float(chain.count);
        *rest_centre = rest_sum * inverse;
        *centre = sum * inverse;
        ages_vec3 rest_forward, forward;
        if (chain.count == 1) {
            const ages_quat delta = c.out[c.target.chains.bones[chain.first]].q *
                                    anim::quat_inverse(c.target.chains.ref_global[chain.first].q);
            rest_forward = c.space.forward();
            forward = delta * rest_forward;
        } else {
            const uint32_t last = chain.first + chain.count - 1;
            rest_forward = c.target.chains.ref_global[last].t - c.target.chains.ref_global[chain.first].t;
            forward = c.out[c.target.chains.bones[last]].t - c.out[c.target.chains.bones[chain.first]].t;
        }
        *turn = horizontal_turn(c.space, rest_forward, forward);
        return true;
    }
    default: {  // AGES_RT_WARP_DIR_ROOT_BONE
        *rest_centre = c.target.ref_global[0].t;
        *centre = c.out[0].t;
        const ages_quat delta = c.out[0].q * anim::quat_inverse(c.target.ref_global[0].q);
        *turn = horizontal_turn(c.space, c.space.forward(), delta * c.space.forward());
        return true;
    }
    }
}

void stride_run(Context& c, void* data, float alpha)
{
    StrideData& d = *static_cast<StrideData*>(data);
    const ages_rt_stride_warping_settings& s = *d.settings;
    ages_vec3 rest_centre = {}, centre = {};
    ages_quat turn = anim::quat_identity();
    if (!body_frame(c, d, &rest_centre, &centre, &turn)) return;

    const ages_vec3 forward = turn * c.space.forward();
    // Which way is "sideways" cancels out between these two.
    const ages_vec3 side = dmath::cross(forward, c.space.up());
    const ages_vec3 rest_side = dmath::cross(c.space.forward(), c.space.up());

    for (uint32_t i = 0; i < d.goals.size(); ++i) {
        const Warped& warped_goal = d.goals[i];
        Goal& goal = d.target->goals[warped_goal.goal];
        const ages_vec3 on_body = turn * (warped_goal.rest - rest_centre) + centre;
        // Scale the distance from the plane through the goal's place on the turned body.
        const float ahead = dmath::dot(goal.position - on_body, forward);
        ages_vec3 position = goal.position + forward * (ahead * (s.warp_forwards - 1.0f));
        const float side_weight = dmath::dot(dmath::normalize(warped_goal.rest), rest_side);
        position += side * (s.sideways_offset * side_weight);
        const ages_vec3 origin = c.space.horizontal(centre) + c.space.up() * c.space.vertical(position);
        position = origin + (position - origin) * s.warp_splay;
        goal.position = dmath::lerp(goal.position, position, warped_goal.alpha * alpha);
    }
}

const float* stride_alpha(const OpDef& def)
{
    return &static_cast<const ages_rt_stride_warping_settings*>(def.settings)->alpha;
}

}  // namespace

const OpType kStrideWarpingOp = {stride_create, stride_destroy, nullptr, nullptr, nullptr, stride_run,
                                 nullptr,       nullptr,        nullptr, nullptr, nullptr, stride_alpha};

}  // namespace rt
}  // namespace retarget
}  // namespace ages
