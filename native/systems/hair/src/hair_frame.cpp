// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// frame_begin (MAIN) -> simulate_range (RANGE) -> frame_end (MAIN).
#include "src/hair_internal.hpp"

namespace ages {
namespace hair {

using namespace ages::dmath;

// Links an instance whose assets arrived after a state load.
ages_result ensure_linked(ages_plugin_ctx* ctx, Instance& in)
{
    if (in.linked) return AGES_OK;
    Asset* groom = ctx->asset(in.groom_id, AGES_ASSET_HAIR_GROOM);
    Asset* binding = in.binding_id ? ctx->asset(in.binding_id, AGES_ASSET_HAIR_BINDING) : nullptr;
    if (!groom || (in.binding_id && !binding)) return AGES_ERR_STATE;
    const ages_result r = link_instance(in, *groom, binding, ctx->host.space().meters_per_unit);
    if (r != AGES_OK) return r;
    ++groom->users;
    if (binding) ++binding->users;
    return AGES_OK;
}

namespace {

bool finite3(ages_vec3 v)
{
    return __builtin_isfinite(v.x) && __builtin_isfinite(v.y) && __builtin_isfinite(v.z);
}

bool finite_quat(ages_quat q)
{
    return __builtin_isfinite(q.x) && __builtin_isfinite(q.y) && __builtin_isfinite(q.z) && __builtin_isfinite(q.w);
}

bool valid_transform(const ages_transform& t)
{
    const float l = t.rot.x * t.rot.x + t.rot.y * t.rot.y + t.rot.z * t.rot.z + t.rot.w * t.rot.w;
    return finite3(t.pos) && finite_quat(t.rot) && l > 0.5f && l < 1.5f && finite3(t.scale) && t.scale.x > 0.0f;
}

ages_result check_input(ages_plugin_ctx* ctx, const ages_hair_frame_input& in)
{
    Instance* inst = ctx->instance(in.instance);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = ensure_linked(ctx, *inst);
    if (r != AGES_OK) return r;
    if (!(in.dt >= 0.0f) || !__builtin_isfinite(in.dt) || !valid_transform(in.transform) || !finite3(in.wind_m_s)) {
        return AGES_ERR_INVALID_ARG;
    }
    const uint64_t guide_points = (uint64_t)inst->guide_count * inst->points;
    if (!in.out_deltas.data || in.out_deltas.count != guide_points ||
        in.out_deltas.stride != sizeof(ages_hair_gpu_guide_delta)) {
        return AGES_ERR_INVALID_ARG;
    }
    if (inst->binding_id &&
        (!in.skinned_vertices.data || in.skinned_vertices.count != inst->unique_vertices ||
         in.skinned_vertices.stride < sizeof(ages_vec3))) {
        return AGES_ERR_INVALID_ARG;
    }
    if (in.colliders.count > AGES_HAIR_MAX_COLLIDERS ||
        (in.colliders.count && (!in.colliders.data || in.colliders.stride < sizeof(ages_hair_collider)))) {
        return AGES_ERR_INVALID_ARG;
    }
    return AGES_OK;
}

// World colliders into the instance's simulation space.
void add_colliders(ages_plugin_ctx* ctx, FrameEntry& e, ages_vec3 instance_linear_cm, ages_vec3 instance_angular)
{
    const float to_cm = ctx->host.space().meters_per_unit * 100.0f;
    const ages_transform& t = e.input.transform;
    const ages_quat inv = quat_conjugate(t.rot);
    const uint8_t* data = static_cast<const uint8_t*>(e.input.colliders.data);
    e.first_collider = ctx->colliders.size();
    for (uint64_t i = 0; i < e.input.colliders.count; ++i) {
        ages_hair_collider c;
        memcpy(&c, data + i * e.input.colliders.stride, sizeof(c));
        if (c.type < AGES_HAIR_COLLIDER_SPHERE || c.type > AGES_HAIR_COLLIDER_BOX) continue;
        if (!finite3(c.a) || !finite3(c.b) || !finite_quat(c.rot) || !(c.radius >= 0.0f) ||
            !finite3(c.linear_velocity) || !finite3(c.angular_velocity)) {
            continue;
        }
        const ages_vec3 centre = c.type == AGES_HAIR_COLLIDER_CAPSULE ? scale(add(c.a, c.b), 0.5f) : c.a;
        const ages_vec3 arm_cm = scale(sub(centre, t.pos), to_cm);
        const ages_vec3 point_velocity = add(instance_linear_cm, cross(instance_angular, arm_cm));
        LocalCollider l;
        l.type = c.type;
        l.radius = c.radius * to_cm;
        l.a = quat_rotate(inv, scale(sub(c.a, t.pos), to_cm));
        l.b = c.type == AGES_HAIR_COLLIDER_BOX ? scale(c.b, to_cm) // half extents
                                               : quat_rotate(inv, scale(sub(c.b, t.pos), to_cm));
        l.rot = quat_normalize(quat_mul(inv, c.rot));
        l.linear_velocity = quat_rotate(inv, sub(scale(c.linear_velocity, to_cm), point_velocity));
        l.angular_velocity = quat_rotate(inv, sub(c.angular_velocity, instance_angular));
        ctx->colliders.push(l); // reserved by frame_begin
    }
    e.collider_count = ctx->colliders.size() - e.first_collider;
}

void prepare(ages_plugin_ctx* ctx, FrameEntry& e)
{
    Instance& in = *e.instance;
    const ages_hair_params& p = in.params;
    const float mpu = ctx->host.space().meters_per_unit;
    const ages_transform& t = e.input.transform;
    const ages_quat inv = quat_conjugate(t.rot);
    const float dt = e.input.dt;
    e.unit_to_cm = mpu * 100.0f * t.scale.x;
    e.simulate = (e.input.flags & AGES_HAIR_FRAME_SIMULATE) != 0u && p.solver != AGES_HAIR_SOLVER_NONE;
    e.reset = (e.input.flags & AGES_HAIR_FRAME_RESET) != 0u;

    ages_vec3 linear = v3(0.0f, 0.0f, 0.0f), angular = v3(0.0f, 0.0f, 0.0f);
    ages_vec3 linear_acc = linear, angular_acc = angular;
    if (in.has_last_transform) {
        const ages_vec3 moved = sub(t.pos, in.last_transform.pos);
        if (length(moved) * mpu > p.teleport_distance_m) {
            e.reset = true;
        } else if (dt > 1e-6f && !e.reset) {
            linear = scale(moved, 1.0f / dt);
            ages_quat d = quat_normalize(quat_mul(t.rot, quat_conjugate(in.last_transform.rot)));
            if (d.w < 0.0f) d = ages_quat{-d.x, -d.y, -d.z, -d.w};
            const ages_vec3 axis = v3(d.x, d.y, d.z);
            const float s = length(axis);
            if (s > 1e-7f) angular = scale(axis, 2.0f * atan2(s, d.w) / (s * dt));
            linear_acc = scale(sub(linear, in.last_linear), 1.0f / dt);
            angular_acc = scale(sub(angular, in.last_angular), 1.0f / dt);
        }
    }
    if (e.reset) {
        linear = angular = linear_acc = angular_acc = v3(0.0f, 0.0f, 0.0f);
        ++ctx->reset_count;
    }
    // A paused frame (dt 0) keeps the previous velocities.
    if (e.reset || dt > 1e-6f) {
        in.last_linear = linear;
        in.last_angular = angular;
    }
    in.last_transform = t;
    in.has_last_transform = true;

    const bool scaled = (p.flags & AGES_HAIR_PARAM_LOCAL_SPACE) != 0u;
    const float linear_scale = scaled ? p.linear_velocity_scale : 1.0f;
    const float angular_scale = scaled ? p.angular_velocity_scale : 1.0f;
    const float to_cm = mpu * 100.0f;
    e.motion.linear_acceleration = quat_rotate(inv, scale(linear_acc, to_cm * linear_scale));
    e.motion.angular_velocity = quat_rotate(inv, scale(angular, angular_scale));
    e.motion.angular_acceleration = quat_rotate(inv, scale(angular_acc, angular_scale));
    e.gravity = quat_rotate(inv, scale(v3(p.gravity_m_s2[0], p.gravity_m_s2[1], p.gravity_m_s2[2]), 100.0f));
    // Air velocity relative to the (unscaled part of the) instance motion.
    const ages_vec3 air = add(v3(p.air_velocity_m_s[0], p.air_velocity_m_s[1], p.air_velocity_m_s[2]),
                              e.input.wind_m_s);
    e.air_velocity = quat_rotate(inv, sub(scale(air, 100.0f), scale(linear, to_cm * linear_scale)));

    // Fixed step.
    e.h = 1.0f / (float)p.steps_per_second;
    e.steps = 0u;
    if (e.simulate && !e.reset && in.initialised) {
        in.accumulator += (double)dt;
        const double h = 1.0 / (double)p.steps_per_second;
        const double whole = in.accumulator / h;
        if (whole >= (double)p.max_steps_per_frame) {
            e.steps = p.max_steps_per_frame;
            in.accumulator = 0.0; // drop the backlog
        } else {
            e.steps = (uint32_t)whole;
            in.accumulator -= (double)e.steps * h;
        }
    } else {
        in.accumulator = 0.0;
    }
    e.alpha = (float)(in.accumulator * (double)p.steps_per_second);
    in.steps_last_frame = e.steps;

    add_colliders(ctx, e, scale(linear, to_cm * linear_scale), scale(angular, angular_scale));
}

} // namespace

ages_result AGES_CALL frame_begin(ages_plugin_ctx* ctx, const ages_hair_frame_input* inputs, uint32_t count,
                                  ages_hair_frame_info* out)
{
    if (!ctx || (count && !inputs) || !out || out->size < sizeof(*out) || count > AGES_HAIR_MAX_INSTANCES ||
        out->version != AGES_HAIR_STRUCT_VERSION) {
        return AGES_ERR_INVALID_ARG;
    }
    if (ctx->frame_open) return AGES_ERR_STATE;

    // Validate everything before any instance changes.
    uint64_t colliders = 0u;
    uint64_t items = 0u;
    for (uint32_t i = 0u; i < count; ++i) {
        const ages_result r = check_input(ctx, inputs[i]);
        if (r != AGES_OK) return r;
        for (uint32_t j = 0u; j < i; ++j) {
            if (inputs[j].instance.id == inputs[i].instance.id) return AGES_ERR_INVALID_ARG;
        }
        colliders += inputs[i].colliders.count;
        items += ctx->instance(inputs[i].instance)->guide_count;
    }
    if (items > 0x7FFFFFFFu) return AGES_ERR_UNSUPPORTED;
    if (!ctx->frame.resize(count) || !ctx->colliders.reserve((uint32_t)colliders)) return AGES_ERR_OUT_OF_MEMORY;

    ctx->colliders.clear();
    ctx->reset_count = 0u;
    ctx->frame_start_ns = ctx->host.api()->time_ns(ctx->host.api()->user);
    uint32_t first = 0u, max_steps = 0u;
    for (uint32_t i = 0u; i < count; ++i) {
        FrameEntry& e = ctx->frame[i];
        e.input = inputs[i];
        e.instance = ctx->instance(inputs[i].instance);
        e.first_item = first;
        prepare(ctx, e);
        e.instance->in_frame = true;
        first += e.instance->guide_count;
        if (e.steps > max_steps) max_steps = e.steps;
    }
    ctx->item_count = first;
    ctx->frame_open = true;
    out->item_count = first;
    out->instance_count = count;
    out->max_steps = max_steps;
    out->_pad0 = 0u;
    return AGES_OK;
}

ages_result AGES_CALL simulate_range(ages_plugin_ctx* ctx, uint32_t begin, uint32_t end)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (!ctx->frame_open) return AGES_ERR_STATE;
    if (begin >= end || end > ctx->item_count) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0u; i < ctx->frame.size(); ++i) {
        const FrameEntry& e = ctx->frame[i];
        const uint32_t first = e.first_item;
        const uint32_t last = first + e.instance->guide_count;
        if (end <= first || begin >= last) continue;
        const Asset* binding =
            e.instance->binding_id ? ctx->asset(e.instance->binding_id, AGES_ASSET_HAIR_BINDING) : nullptr;
        const uint32_t from = begin > first ? begin - first : 0u;
        const uint32_t to = (end < last ? end : last) - first;
        for (uint32_t g = from; g < to; ++g) simulate_guide(e, binding, ctx->colliders.data(), g);
    }
    return AGES_OK;
}

ages_result AGES_CALL frame_end(ages_plugin_ctx* ctx, ages_hair_stats* out_stats)
{
    if (!ctx || (out_stats && (out_stats->size < sizeof(*out_stats) || out_stats->version != AGES_HAIR_STRUCT_VERSION))) {
        return AGES_ERR_INVALID_ARG;
    }
    if (!ctx->frame_open) return AGES_ERR_STATE;
    uint32_t guides = 0u, points = 0u, steps = 0u, contacts = 0u;
    for (uint32_t i = 0u; i < ctx->frame.size(); ++i) {
        const FrameEntry& e = ctx->frame[i];
        Instance& in = *e.instance;
        in.initialised = true; // every item must have run
        in.in_frame = false;
        guides += in.guide_count;
        points += in.guide_count * in.points;
        if (e.steps > steps) steps = e.steps;
        // Only instances that stepped: the per-guide counts are not part of the state.
        if (e.steps || e.reset) {
            for (uint32_t g = 0u; g < in.guide_count; ++g) contacts += in.contacts[g];
        }
    }
    if (out_stats) {
        out_stats->instance_count = ctx->frame.size();
        out_stats->guide_count = guides;
        out_stats->point_count = points;
        out_stats->max_steps = steps;
        out_stats->contact_count = contacts;
        out_stats->reset_count = ctx->reset_count;
        out_stats->frame_ns = ctx->host.api()->time_ns(ctx->host.api()->user) - ctx->frame_start_ns;
    }
    ctx->frame.clear();
    ctx->colliders.clear();
    ctx->item_count = 0u;
    ctx->frame_open = false;
    return AGES_OK;
}

} // namespace hair
} // namespace ages
