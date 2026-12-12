// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Runtime changes: control data, modifiers, targets, profiles, blend ramps and
// hit reactions. Ordering and sparse-update semantics are described in
// ages_physanim.h; ramps and reactions are our own.
#include "physanim_internal.hpp"

namespace ages {
namespace physanim {
namespace {

// Does an update with `flags`/`target` name this member?
bool matches(uint32_t flags, uint32_t target, uint32_t name, uint64_t set_mask, const uint32_t* set_names,
             uint32_t set_count)
{
    if (flags & AGES_PHYSANIM_UPDATE_TARGET_ALL) return true;
    if (!(flags & AGES_PHYSANIM_UPDATE_TARGET_SET)) return name == target;
    for (uint32_t i = 0; i < set_count; ++i)
        if (set_names[i] == target) return (set_mask >> i) & 1u;
    return false;
}

template <class Fn>
bool for_controls(const AssetView& v, uint32_t flags, uint32_t target, Fn fn)
{
    bool found = false;
    for (uint32_t i = 0; i < v.n.control_count; ++i)
        if (matches(flags, target, v.controls[i].name_id, v.controls[i].set_mask, v.control_set_names,
                    v.n.control_set_count)) {
            fn(i);
            found = true;
        }
    return found;
}

template <class Fn>
bool for_bodies(const AssetView& v, uint32_t flags, uint32_t target, Fn fn)
{
    bool found = false;
    for (uint32_t i = 0; i < v.n.body_count; ++i)
        if (matches(flags, target, v.bone_name_ids[v.bodies[i].bone], v.bodies[i].set_mask, v.body_set_names,
                    v.n.body_set_count)) {
            fn(i);
            found = true;
        }
    return found;
}

// Common checks of the MAIN setters.
ages_result begin(ages_plugin_ctx* ctx, ages_physanim_instance id, const void* items, uint32_t count, Instance** out)
{
    if (!ctx || (count && !items)) return AGES_ERR_INVALID_ARG;
    *out = find_instance(ctx, id);
    return *out ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

void note(ages_result* first, ages_result r)
{
    if (*first == AGES_OK) *first = r;
}

}  // namespace

void apply_control_update(const AssetView& v, Instance& inst, const ages_physanim_control_update& u, bool* found)
{
    *found = for_controls(v, u.flags, u.target, [&](uint32_t i) {
        ages_physanim_control_data& d = inst.controls[i].data;
        const ages_physanim_control_data& in = u.data;
        const uint32_t m = u.field_mask;
        if (m & AGES_PHYSANIM_FIELD_LINEAR_STRENGTH) d.linear_strength = in.linear_strength;
        if (m & AGES_PHYSANIM_FIELD_LINEAR_DAMPING_RATIO) d.linear_damping_ratio = in.linear_damping_ratio;
        if (m & AGES_PHYSANIM_FIELD_LINEAR_EXTRA_DAMPING) d.linear_extra_damping = in.linear_extra_damping;
        if (m & AGES_PHYSANIM_FIELD_MAX_FORCE) d.max_force = in.max_force;
        if (m & AGES_PHYSANIM_FIELD_ANGULAR_STRENGTH) d.angular_strength = in.angular_strength;
        if (m & AGES_PHYSANIM_FIELD_ANGULAR_DAMPING_RATIO) d.angular_damping_ratio = in.angular_damping_ratio;
        if (m & AGES_PHYSANIM_FIELD_ANGULAR_EXTRA_DAMPING) d.angular_extra_damping = in.angular_extra_damping;
        if (m & AGES_PHYSANIM_FIELD_MAX_TORQUE) d.max_torque = in.max_torque;
        if (m & AGES_PHYSANIM_FIELD_LINEAR_TARGET_VELOCITY)
            d.linear_target_velocity_multiplier = in.linear_target_velocity_multiplier;
        if (m & AGES_PHYSANIM_FIELD_ANGULAR_TARGET_VELOCITY)
            d.angular_target_velocity_multiplier = in.angular_target_velocity_multiplier;
        if (m & AGES_PHYSANIM_FIELD_CONTROL_POINT) d.custom_control_point = in.custom_control_point;
        const uint32_t flag_mask = m >> 16;
        d.flags = (d.flags & ~flag_mask) | (in.flags & flag_mask);
        inst.controls[i].sent = 0;  // the control point may have moved
    });
}

void apply_modifier_update(const AssetView& v, Instance& inst, const ages_physanim_modifier_update& u, bool* found)
{
    *found = for_bodies(v, u.flags, u.target, [&](uint32_t i) {
        ages_physanim_modifier_data& d = inst.bodies[i].modifier;
        const ages_physanim_modifier_data& in = u.data;
        const uint32_t m = u.field_mask;
        if (m & AGES_PHYSANIM_MODFIELD_MOVEMENT) d.movement = in.movement;
        if (m & AGES_PHYSANIM_MODFIELD_GRAVITY) d.gravity_multiplier = in.gravity_multiplier;
        if (m & AGES_PHYSANIM_MODFIELD_BLEND_WEIGHT) d.physics_blend_weight = in.physics_blend_weight;
        if (m & AGES_PHYSANIM_MODFIELD_TARGET_SPACE) d.kinematic_target_space = in.kinematic_target_space;
        const uint32_t flag_mask = m >> 16;
        d.flags = (d.flags & ~flag_mask) | (in.flags & flag_mask);
    });
}

ages_result AGES_CALL space_settings_set(ages_plugin_ctx* ctx, ages_physanim_instance id,
                                         const ages_physanim_space_settings* s)
{
    Instance* inst = nullptr;
    const ages_result r = begin(ctx, id, nullptr, 0, &inst);
    if (r != AGES_OK) return r;
    if (!s) {
        default_space_settings(ctx->host.space(), &inst->space);
        return AGES_OK;
    }
    if (s->size < sizeof(*s)) return AGES_ERR_INVALID_ARG;
    if (s->version != AGES_PHYSANIM_SPACE_SETTINGS_VERSION) return AGES_ERR_VERSION;
    // Listed one by one: indexing past a member trips -Warray-bounds.
    const float values[] = {s->world_alpha, s->velocity_scale_up, s->damping_alpha, s->max_linear_velocity,
                            s->max_angular_velocity, s->max_linear_acceleration, s->max_angular_acceleration,
                            s->linear_acceleration_alpha, s->coriolis_alpha, s->centrifugal_alpha, s->euler_alpha,
                            s->angular_acceleration_alpha, s->linear_velocity_alpha, s->angular_velocity_alpha};
    for (const float value : values)
        if (!finite(value) || value < 0.0f) return AGES_ERR_INVALID_ARG;
    if (!finite(s->external_linear_velocity) || !finite(s->external_angular_velocity) || !finite(s->external_linear_drag))
        return AGES_ERR_INVALID_ARG;
    inst->space = *s;
    inst->space.size = sizeof(*s);
    return AGES_OK;
}

ages_result AGES_CALL controls_set(ages_plugin_ctx* ctx, ages_physanim_instance id,
                                   const ages_physanim_control_update* updates, uint32_t count)
{
    Instance* inst = nullptr;
    const ages_result r = begin(ctx, id, updates, count, &inst);
    if (r != AGES_OK) return r;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        if (!data_finite(updates[i].data)) {
            note(&first, AGES_ERR_INVALID_ARG);
            continue;
        }
        bool found = false;
        apply_control_update(view_of(ctx, *inst), *inst, updates[i], &found);
        if (!found) note(&first, AGES_ERR_NOT_FOUND);
    }
    return first;
}

ages_result AGES_CALL multipliers_set(ages_plugin_ctx* ctx, ages_physanim_instance id,
                                      const ages_physanim_multiplier_update* updates, uint32_t count)
{
    Instance* inst = nullptr;
    const ages_result r = begin(ctx, id, updates, count, &inst);
    if (r != AGES_OK) return r;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_physanim_multiplier& m = updates[i].multiplier;
        if (!finite(m.linear_strength) || !finite(m.linear_damping_ratio) || !finite(m.linear_extra_damping) ||
            !finite(m.max_force) || !finite(m.angular_strength) || !finite(m.angular_damping_ratio) ||
            !finite(m.angular_extra_damping) || !finite(m.max_torque)) {
            note(&first, AGES_ERR_INVALID_ARG);
            continue;
        }
        if (!for_controls(view_of(ctx, *inst), updates[i].flags, updates[i].target,
                          [&](uint32_t c) { inst->controls[c].multiplier = m; }))
            note(&first, AGES_ERR_NOT_FOUND);
    }
    return first;
}

ages_result AGES_CALL modifiers_set(ages_plugin_ctx* ctx, ages_physanim_instance id,
                                    const ages_physanim_modifier_update* updates, uint32_t count)
{
    Instance* inst = nullptr;
    const ages_result r = begin(ctx, id, updates, count, &inst);
    if (r != AGES_OK) return r;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        if (!modifier_valid(updates[i].data)) {
            note(&first, AGES_ERR_INVALID_ARG);
            continue;
        }
        bool found = false;
        apply_modifier_update(view_of(ctx, *inst), *inst, updates[i], &found);
        if (!found) note(&first, AGES_ERR_NOT_FOUND);
    }
    return first;
}

ages_result AGES_CALL control_targets_set(ages_plugin_ctx* ctx, ages_physanim_instance id,
                                          const ages_physanim_control_target* targets, uint32_t count)
{
    Instance* inst = nullptr;
    const ages_result r = begin(ctx, id, targets, count, &inst);
    if (r != AGES_OK) return r;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_physanim_control_target& t = targets[i];
        if (!finite(t.position) || !finite(t.velocity) || !finite(t.angular_velocity) || !finite(t.orientation)) {
            note(&first, AGES_ERR_INVALID_ARG);
            continue;
        }
        if (!for_controls(view_of(ctx, *inst), t.flags & 3u, t.target, [&](uint32_t c) {
                ControlRt& rt = inst->controls[c];
                rt.target_flags = t.flags & (AGES_PHYSANIM_TARGET_APPLY_CONTROL_POINT << 8);
                rt.target_position = t.position;
                rt.target_velocity = t.velocity;
                rt.target_angular_velocity = t.angular_velocity;
                rt.target_orientation = dmath::quat_normalize(t.orientation);
            }))
            note(&first, AGES_ERR_NOT_FOUND);
    }
    return first;
}

ages_result AGES_CALL kinematic_targets_set(ages_plugin_ctx* ctx, ages_physanim_instance id,
                                            const ages_physanim_kinematic_target* targets, uint32_t count)
{
    Instance* inst = nullptr;
    const ages_result r = begin(ctx, id, targets, count, &inst);
    if (r != AGES_OK) return r;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_physanim_kinematic_target& t = targets[i];
        if (!finite(t.transform)) {
            note(&first, AGES_ERR_INVALID_ARG);
            continue;
        }
        if (!for_bodies(view_of(ctx, *inst), 0, t.target, [&](uint32_t b) {
                inst->bodies[b].has_kinematic_target = 1;
                inst->bodies[b].kinematic_target = t.transform;
                inst->bodies[b].kinematic_target.rot = dmath::quat_normalize(t.transform.rot);
            }))
            note(&first, AGES_ERR_NOT_FOUND);
    }
    return first;
}

ages_result AGES_CALL profile_apply(ages_plugin_ctx* ctx, ages_physanim_instance id, uint32_t name_id)
{
    Instance* inst = nullptr;
    const ages_result r = begin(ctx, id, nullptr, 0, &inst);
    if (r != AGES_OK) return r;
    const AssetView& v = view_of(ctx, *inst);
    if (name_id == 0) {
        reset_to_defaults(v, *inst);
        return AGES_OK;
    }
    for (uint32_t p = 0; p < v.n.profile_count; ++p) {
        const ages_physanim_profile_def& profile = v.profiles[p];
        if (profile.name_id != name_id) continue;
        bool found = false;
        for (uint32_t i = 0; i < profile.control_update_count; ++i)
            apply_control_update(v, *inst, v.control_updates[profile.first_control_update + i], &found);
        for (uint32_t i = 0; i < profile.modifier_update_count; ++i)
            apply_modifier_update(v, *inst, v.modifier_updates[profile.first_modifier_update + i], &found);
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL blend(ages_plugin_ctx* ctx, ages_physanim_instance id, uint32_t target, uint32_t flags,
                            float weight, float duration, int32_t ease)
{
    Instance* inst = nullptr;
    const ages_result r = begin(ctx, id, nullptr, 0, &inst);
    if (r != AGES_OK) return r;
    if (!finite(weight) || weight < 0.0f || weight > 1.0f || !finite(duration) || duration < 0.0f ||
        ease < AGES_EASE_LINEAR || ease > AGES_EASE_QUINTIC_IN_OUT)
        return AGES_ERR_INVALID_ARG;
    const bool found = for_bodies(view_of(ctx, *inst), flags, target, [&](uint32_t i) {
        BodyRt& b = inst->bodies[i];
        b.ramp_from = duration > 0.0f ? b.ramp_value : weight;
        b.ramp_to = weight;
        b.ramp_time = 0.0f;
        b.ramp_duration = duration;
        b.ramp_ease = ease;
        if (duration <= 0.0f) b.ramp_value = weight;
    });
    return found ? AGES_OK : AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL react(ages_plugin_ctx* ctx, ages_physanim_instance id, const ages_physanim_react_desc* d)
{
    Instance* inst = nullptr;
    const ages_result r = begin(ctx, id, d, d ? 1 : 0, &inst);
    if (r != AGES_OK) return r;
    if (!d || d->size < sizeof(*d)) return AGES_ERR_INVALID_ARG;
    if (d->version != AGES_PHYSANIM_REACT_DESC_VERSION) return AGES_ERR_VERSION;
    if (!finite(d->strength_scale) || !finite(d->blend_weight) || !finite(d->attack) || !finite(d->hold) ||
        !finite(d->release) || d->attack < 0.0f || d->hold < 0.0f || d->release < 0.0f || !finite(d->impulse) ||
        !finite(d->point))
        return AGES_ERR_INVALID_ARG;
    const AssetView& v = view_of(ctx, *inst);
    int32_t hit = -1;
    for (uint32_t i = 0; i < v.n.body_count && hit < 0; ++i)
        if (v.bone_name_ids[v.bodies[i].bone] == d->body) hit = int32_t(i);
    if (hit < 0) return AGES_ERR_NOT_FOUND;
    const int32_t hit_bone = v.bodies[hit].bone;
    for (uint32_t i = 0; i < v.n.body_count; ++i) {
        bool affected = int32_t(i) == hit;
        if (!affected && (d->flags & AGES_PHYSANIM_REACT_BELOW))
            for (int32_t b = v.parents[v.bodies[i].bone]; b >= 0 && !affected; b = v.parents[b]) affected = b == hit_bone;
        if (!affected) continue;
        BodyRt& b = inst->bodies[i];
        b.react_active = 1;
        b.react_time = 0.0f;
        b.react_strength = d->strength_scale < 0.0f ? 0.0f : d->strength_scale > 1.0f ? 1.0f : d->strength_scale;
        b.react_weight = d->blend_weight < 0.0f ? 0.0f : d->blend_weight > 1.0f ? 1.0f : d->blend_weight;
        b.react_attack = d->attack;
        b.react_hold = d->hold;
        b.react_release = d->release;
    }
    BodyRt& b = inst->bodies[uint32_t(hit)];
    b.impulse_pending = 1;
    b.impulse = d->impulse;
    b.impulse_point = d->point;
    return AGES_OK;
}

}  // namespace physanim
}  // namespace ages
