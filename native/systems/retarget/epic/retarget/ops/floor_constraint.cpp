// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/RetargetOps/FloorConstraintOp.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: the floor is height zero along the host's up; the foot box and toes
// are built along the host's forward and right; toe filter state is saved.

#include "epic/retarget/ops/one_euro.hpp"
#include "epic/retarget/ops/ops.hpp"

namespace ages {
namespace retarget {
namespace rt {

namespace {

struct Toe {
    int32_t bone;
    ages_vec3 end_local, axis_local;  // the toe tip and pitch axis, in toe space
    OneEuroScalar filter;
};

struct Floor {
    uint32_t item;
    int32_t goal;
    int32_t source_end;        // source bone
    float rest_height_offset;  // target end height minus source end height at rest
    bool foot;
    Transform ankle_rest;
    ages_vec3 corners[4];  // the sole, in ankle space
    uint32_t first_toe, toe_count;
};

struct FloorData {
    const IkTarget* target = nullptr;
    const ages_rt_floor_constraint_settings* settings = nullptr;
    const ages_rt_floor_chain* items = nullptr;
    Array<Floor> floors;
    Array<Toe> toes;
};

void foot_init(const Context& c, Floor& f, const ages_rt_floor_chain& s, int32_t ankle)
{
    f.foot = true;
    f.ankle_rest = c.target.ref_global[ankle];
    const Space& space = c.space;
    const float lateral_side = space.component(f.ankle_rest.t, AGES_AXIS_RIGHT) > 0.0f ? -1.0f : 1.0f;
    const ages_vec3 medial = space.right() * lateral_side;
    const ages_vec3 floor_point = space.horizontal(f.ankle_rest.t) + space.up() * s.foot_vertical_offset;
    const ages_vec3 toe = space.forward() * s.foot_toe_offset;
    const ages_vec3 heel = space.forward() * -s.foot_heel_offset;
    const ages_vec3 inner = medial * s.foot_medial_offset;
    const ages_vec3 outer = medial * -s.foot_lateral_offset;
    const ages_vec3 corners[4] = {floor_point + toe + inner, floor_point + toe + outer, floor_point + heel + inner,
                                  floor_point + heel + outer};
    for (int k = 0; k < 4; ++k) f.corners[k] = f.ankle_rest.inverse_transform_position(corners[k]);
}

Toe make_toe(const Context& c, const ages_rt_floor_toe& s)
{
    const Space& space = c.space;
    const Transform& rest = c.target.ref_global[s.bone];
    const ages_quat yaw = space.heading_rotation(s.yaw_offset);
    ages_vec3 end = rest.t + yaw * (space.forward() * s.length);
    end = space.horizontal(end) + space.up() * s.vertical_offset;
    // Positive turns about this axis raise the tip.
    const ages_vec3 axis = yaw * dmath::cross(space.forward(), space.up());
    return {s.bone, rest.inverse_transform_position(end), rest.inverse_transform_vector(axis), {}};
}

bool floor_create(Host host, Context& c, const OpDef& def, const IkTarget* parent, void** data)
{
    FloorData* d = host.create<FloorData>();
    if (!d) return false;
    *data = d;
    d->target = parent;
    d->settings = static_cast<const ages_rt_floor_constraint_settings*>(def.settings);
    d->items = static_cast<const ages_rt_floor_chain*>(def.items);
    d->floors.init(host, AGES_MEM_STATE);
    d->toes.init(host, AGES_MEM_STATE);
    if (!parent) return false;
    // The items' toe lists, back to back.
    const auto* toes = reinterpret_cast<const ages_rt_floor_toe*>(def.extra);
    uint32_t next_toe = 0;
    for (uint32_t i = 0; i < def.item_count; ++i) {
        const ages_rt_floor_chain& s = d->items[i];
        const uint32_t first_toe = next_toe;
        next_toe += s.toe_count;
        ChainGoal at;
        if (!s.enabled || !find_chain_goal(c, *parent, def.item_chains[i], &at)) continue;
        const ResolvedChain& sc = c.source.chains.chains[at.source_chain];
        const ResolvedChain& tc = parent->chains->chains[at.ik_chain];
        if (sc.count == 0 || tc.count == 0) continue;
        const uint32_t source_last = sc.first + sc.count - 1;
        const uint32_t target_last = tc.first + tc.count - 1;
        Floor f = {};
        f.item = i;
        f.goal = at.goal;
        f.source_end = c.source.chains.bones[source_last];
        f.rest_height_offset = c.space.vertical(parent->chains->ref_global[target_last].t) -
                               c.space.vertical(c.source.chains.ref_global[source_last].t);
        if (s.use_foot || s.use_toes) foot_init(c, f, s, parent->chains->bones[target_last]);
        f.first_toe = d->toes.size();
        if (s.use_toes)
            for (uint32_t k = 0; k < s.toe_count; ++k)
                if (!d->toes.push(make_toe(c, toes[first_toe + k]))) return false;
        f.toe_count = d->toes.size() - f.first_toe;
        if (!d->floors.push(f)) return false;
    }
    return true;
}

void floor_destroy(Host host, void* data) { host.destroy(static_cast<FloorData*>(data)); }

void floor_run(Context& c, void* data, float alpha)
{
    FloorData& d = *static_cast<FloorData*>(data);
    const ages_rt_floor_constraint_settings& settings = *d.settings;
    const float falloff_start = settings.height_falloff_offset;
    const float falloff_end = falloff_start + anim::maxf(0.0f, settings.height_falloff_distance);
    for (uint32_t i = 0; i < d.floors.size(); ++i) {
        const Floor& f = d.floors[i];
        const ages_rt_floor_chain& s = d.items[f.item];
        if (anim::absf(s.alpha) <= 1.0e-8f) continue;
        Goal& goal = d.target->goals[f.goal];
        const float source_height = anim::absf(c.space.vertical(c.source_pose[f.source_end].t));
        if (source_height < falloff_end) {
            const float range = anim::maxf(c.space.cm(1.0f), falloff_end - falloff_start);
            const float falloff =
                source_height < falloff_start ? 1.0f : 1.0f - (source_height - falloff_start) / range;
            const float wanted = source_height + f.rest_height_offset * s.maintain_height_offset;
            const float height = c.space.vertical(goal.position);
            goal.position += c.space.up() * ((wanted - height) * falloff * s.alpha * alpha);
        }
        if (!f.foot) continue;
        // Keep the sole box above the floor.
        const Transform ankle(goal.rotation, goal.position, f.ankle_rest.s);
        float lowest = c.space.vertical(ankle.transform_position(f.corners[0]));
        for (int k = 1; k < 4; ++k)
            lowest = anim::minf(lowest, c.space.vertical(ankle.transform_position(f.corners[k])));
        if (lowest < 0.0f) goal.position += c.space.up() * (-lowest * s.alpha * alpha);
    }
}

// The smallest upward turn about `axis` at `start` that lifts the tip to the floor.
float toe_correction(const Space& space, ages_vec3 start, ages_vec3 end, ages_vec3 axis)
{
    if (space.vertical(end) >= 0.0f) return 0.0f;
    const ages_vec3 r = end - start;
    if (dmath::length_sq(r) <= 1.0e-12f) return 0.0f;
    // Height after a turn of t: (a-c) cos t + b sin t + c + height(start) = 0.
    const float a = space.vertical(r);
    const float b = space.vertical(dmath::cross(axis, r));
    const float cc = space.vertical(axis) * dmath::dot(axis, r);
    const float cos_part = a - cc;
    const float offset = cc + space.vertical(start);
    const float size = dmath::sqrt(cos_part * cos_part + b * b);
    if (size < 1.0e-8f) return 0.0f;
    const float phase = dmath::atan2(b, cos_part);
    const float spread = anim::det_acos(anim::clampf(-offset / size, -1.0f, 1.0f));
    const float first = anim::wrap_angle(phase + spread);
    const float second = anim::wrap_angle(phase - spread);
    if (first >= 0.0f && second >= 0.0f) return anim::minf(first, second);
    if (first >= 0.0f) return first;
    return second >= 0.0f ? second : 0.0f;
}

void floor_after_parent(Context& c, void* data, float alpha)
{
    FloorData& d = *static_cast<FloorData*>(data);
    for (uint32_t i = 0; i < d.floors.size(); ++i) {
        const Floor& f = d.floors[i];
        const ages_rt_floor_chain& s = d.items[f.item];
        const OneEuroParams params = {s.toes_responsiveness, s.toes_cutoff_frequency,
                                      s.toes_velocity_cutoff_frequency};
        for (uint32_t k = 0; k < f.toe_count; ++k) {
            Toe& toe = d.toes[f.first_toe + k];
            Transform global = c.out[toe.bone];
            const ages_vec3 end = global.transform_position(toe.end_local);
            const ages_vec3 axis = dmath::normalize(global.transform_vector(toe.axis_local));
            float angle = toe_correction(c.space, global.t, end, axis);
            angle = one_euro_update(toe.filter, angle, c.dt, params) * s.toes_alpha * s.alpha * alpha;
            global.q = anim::quat_normalize(dmath::quat_axis_angle(axis, angle) * global.q);
            set_global_and_children(c.target.skeleton(), c.out, c.mark.data(), toe.bone, global);
        }
    }
}

void floor_reset(void* data)
{
    FloorData& d = *static_cast<FloorData*>(data);
    for (uint32_t i = 0; i < d.toes.size(); ++i) d.toes[i].filter = {};
}

bool floor_save(const void* data, BlobWriter& w)
{
    const FloorData& d = *static_cast<const FloorData*>(data);
    w.put(d.toes.size());
    for (uint32_t i = 0; i < d.toes.size(); ++i) w.put(d.toes[i].filter);
    return w.ok();
}

ages_result floor_load(void* data, BlobReader& r)
{
    FloorData& d = *static_cast<FloorData*>(data);
    uint32_t count = 0;
    if (r.get(&count) < 0 || count != d.toes.size()) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < count; ++i) {
        OneEuroScalar s;
        if (r.get(&s) < 0 || !anim::finitef(s.value) || !anim::finitef(s.raw) || !anim::finitef(s.derivative) ||
            s.started > 1)
            return AGES_ERR_CORRUPT_DATA;
        d.toes[i].filter = s;
    }
    return AGES_OK;
}

const float* floor_alpha(const OpDef& def)
{
    return &static_cast<const ages_rt_floor_constraint_settings*>(def.settings)->alpha;
}

}  // namespace

const OpType kFloorConstraintOp = {floor_create,       floor_destroy, nullptr,    nullptr,    nullptr, floor_run,
                                   floor_after_parent, floor_reset,   floor_save, floor_load, nullptr, floor_alpha};

}  // namespace rt
}  // namespace retarget
}  // namespace ages
