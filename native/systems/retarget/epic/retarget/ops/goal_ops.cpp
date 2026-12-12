// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/RetargetOps/BlendToSourceOp.cpp, Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/RetargetOps/OffsetGoalsOp.cpp, Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/RetargetOps/ScaleGoalsOp.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: the chains of an op are its own list; per-axis weights and heights go
// through the host's axes; the op alpha is a run argument.

#include "epic/retarget/ops/ops.hpp"

namespace ages {
namespace retarget {
namespace rt {

namespace {

struct Row {
    ChainGoal at;
    uint32_t item;
};

// The listed chains that have a goal under the parent Run IK op.
struct GoalRows {
    const IkTarget* target = nullptr;
    const void* settings = nullptr;
    const void* items = nullptr;
    Array<Row> rows;
};

bool rows_create(Host host, Context& c, const OpDef& def, const IkTarget* parent, void** data)
{
    GoalRows* d = host.create<GoalRows>();
    if (!d) return false;
    *data = d;
    d->target = parent;
    d->settings = def.settings;
    d->items = def.items;
    d->rows.init(host, AGES_MEM_STATE);
    if (!parent) return false;
    for (uint32_t i = 0; i < def.item_count; ++i) {
        Row row = {{}, i};
        if (find_chain_goal(c, *parent, def.item_chains[i], &row.at) && !d->rows.push(row)) return false;
    }
    return true;
}

void rows_destroy(Host host, void* data) { host.destroy(static_cast<GoalRows*>(data)); }

void blend_run(Context& c, void* data, float alpha)
{
    GoalRows& d = *static_cast<GoalRows*>(data);
    if (alpha <= 1.0e-4f) return;
    const auto* items = static_cast<const ages_rt_blend_chain*>(d.items);
    for (uint32_t i = 0; i < d.rows.size(); ++i) {
        const Row& row = d.rows[i];
        const ages_rt_blend_chain& s = items[row.item];
        if (s.blend_to_source <= 1.0e-4f) continue;
        const ResolvedChain& sc = c.source.chains.chains[row.at.source_chain];
        const ResolvedChain& tc = d.target->chains->chains[row.at.ik_chain];
        if (sc.count == 0 || tc.count == 0) continue;
        const uint32_t source_last = sc.first + sc.count - 1;
        const Transform& source_end = c.source_pose[c.source.chains.bones[source_last]];
        Goal& goal = d.target->goals[row.at.goal];

        const float position_alpha = s.blend_to_source * s.translation_alpha * alpha;
        if (position_alpha > 1.0e-4f) {
            ages_vec3 location = source_end.t;
            if (c.has_pelvis && s.apply_pelvis_offset > 1.0e-4f)
                location += scale_horizontal_vertical(c.space, c.pelvis.translation_delta,
                                                      c.pelvis.affect_ik_horizontal, c.pelvis.affect_ik_vertical) *
                            s.apply_pelvis_offset;
            float weights[3];
            for (int k = 0; k < 3; ++k) weights[k] = position_alpha * s.translation_axis_alpha[k];
            goal.position += scale_space_axes(c.space, location - goal.position, weights);
        }

        const float rotation_alpha = alpha * s.rotation_alpha * s.blend_to_source;
        if (rotation_alpha > 1.0e-4f) {
            const ages_quat delta = anim::quat_normalize(
                source_end.q * anim::quat_inverse(c.source.chains.ref_global[source_last].q));
            const ages_quat wanted = delta * d.target->chains->ref_global[tc.first + tc.count - 1].q;
            goal.rotation = anim::quat_nlerp(goal.rotation, wanted, rotation_alpha);
        }
    }
}

void offset_run(Context&, void* data, float alpha)
{
    GoalRows& d = *static_cast<GoalRows*>(data);
    const auto* items = static_cast<const ages_rt_offset_chain*>(d.items);
    const auto* settings = static_cast<const ages_rt_offset_goals_settings*>(d.settings);
    for (uint32_t i = 0; i < d.rows.size(); ++i) {
        const Row& row = d.rows[i];
        const ages_rt_offset_chain& s = items[row.item];
        if (s.alpha < 1.0e-4f || alpha <= 1.0e-4f) continue;
        Goal& goal = d.target->goals[row.at.goal];

        const ages_quat turned = s.global_rotation * goal.rotation * s.local_rotation;
        goal.rotation = anim::quat_nlerp(goal.rotation, anim::quat_normalize(turned),
                                         s.alpha * alpha * settings->rotation_alpha);

        const ages_vec3 moved = goal.position + s.global_translation + goal.rotation * s.local_translation;
        goal.position = dmath::lerp(goal.position, moved, s.alpha * alpha * settings->translation_alpha);
    }
}

void scale_run(Context& c, void* data, float alpha)
{
    GoalRows& d = *static_cast<GoalRows*>(data);
    if (alpha <= 1.0e-4f) return;
    const auto* items = static_cast<const ages_rt_scale_chain*>(d.items);
    for (uint32_t i = 0; i < d.rows.size(); ++i) {
        const Row& row = d.rows[i];
        const ages_rt_scale_chain& s = items[row.item];
        const bool scaling =
            anim::absf(s.scale_vertical - 1.0f) > 1.0e-8f || anim::absf(s.scale_horizontal - 1.0f) > 1.0e-8f;
        const bool extending = anim::absf(s.scale_along_chain - 1.0f) > 1.0e-8f;
        const ResolvedChain& tc = d.target->chains->chains[row.at.ik_chain];
        if ((!scaling && !extending) || tc.count == 0) continue;
        Goal& goal = d.target->goals[row.at.goal];
        ages_vec3 position = goal.position;
        if (scaling)
            position = scale_horizontal_vertical(c.space, position, s.scale_horizontal, s.scale_vertical);
        if (extending) {
            const ages_vec3 start = c.out[d.target->chains->bones[tc.first]].t;
            position = start + (position - start) * s.scale_along_chain;
        }
        goal.position = dmath::lerp(goal.position, position, alpha);
    }
}

const float* blend_alpha(const OpDef& def)
{
    return &static_cast<const ages_rt_blend_to_source_settings*>(def.settings)->alpha;
}
const float* offset_alpha(const OpDef& def)
{
    return &static_cast<const ages_rt_offset_goals_settings*>(def.settings)->alpha;
}
const float* scale_alpha(const OpDef& def)
{
    return &static_cast<const ages_rt_scale_goals_settings*>(def.settings)->alpha;
}

}  // namespace

const OpType kBlendToSourceOp = {rows_create, rows_destroy, nullptr, nullptr, nullptr, blend_run,
                                 nullptr,     nullptr,      nullptr, nullptr, nullptr, blend_alpha};
const OpType kOffsetGoalsOp = {rows_create, rows_destroy, nullptr, nullptr, nullptr, offset_run,
                               nullptr,     nullptr,      nullptr, nullptr, nullptr, offset_alpha};
const OpType kScaleGoalsOp = {rows_create, rows_destroy, nullptr, nullptr, nullptr, scale_run,
                              nullptr,     nullptr,      nullptr, nullptr, nullptr, scale_alpha};

}  // namespace rt
}  // namespace retarget
}  // namespace ages
