// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// step, step_range and debug lines: frame validation and unit conversion around
// instance_step. The per-frame 5.9 rules are in epic/solver/frame_rules.cpp.
#include <string.h>

#include "context.hpp"
#include "epic/solver/frame_rules.hpp"

namespace ages {
namespace cloth {

namespace {

constexpr float kAirDensity = 1.225f;        // kg/m^3 (the 5.9 solver default)
constexpr uint32_t kMinParallelParticles = 256;
constexpr uint32_t kMaxWorldPerItem = AGES_CLOTH_MAX_WORLD_COLLIDERS;

bool fin(float f) { return __builtin_isfinite(f); }

bool finite_transform(const ages_transform& t)
{
    return finite3(t.pos) && finite3(t.scale) && fin(t.rot.x) && fin(t.rot.y) && fin(t.rot.z) && fin(t.rot.w);
}

ages_result check_frame(const ages_cloth_step_frame* f)
{
    if (!f || f->size < sizeof(*f) || f->version != AGES_CLOTH_DESC_VERSION) return AGES_ERR_INVALID_ARG;
    if ((f->item_count && !f->items) || (f->bone_total && !f->bones) || (f->world_collider_total && !f->world_colliders)
        || !fin(f->max_dt) || f->max_dt < 0.f)
        return AGES_ERR_INVALID_ARG;
    return AGES_OK;
}

ages_result step_item(ages_plugin_ctx& ctx, const ages_cloth_step_frame& frame, uint32_t index, const Parallel& par)
{
    const ages_cloth_step_item& item = frame.items[index];
    ages_cloth_step_result* result = frame.results ? &frame.results[index] : nullptr;
    if (result) memset(result, 0, sizeof *result);
    InstanceRecord* rec = ctx.find_instance(item.instance.id);
    if (!rec) {
        if (result) result->result = AGES_ERR_INVALID_HANDLE;
        return AGES_ERR_INVALID_HANDLE;
    }
    if (!rec->enabled) {
        if (rec->disabled_steps < 2) ++rec->disabled_steps;
        return AGES_OK;
    }

    bool valid = finite_transform(item.component_to_world) && finite3(item.gravity) && finite3(item.wind_velocity)
        && fin(item.dt) && item.dt >= 0.f && fin(item.velocity_scale)
        && uint64_t(item.bone_offset) + rec->bone_count <= frame.bone_total
        && uint64_t(item.world_collider_offset) + item.world_collider_count <= frame.world_collider_total
        && rec->bone_scratch.size() >= rec->bone_count;
    for (uint32_t i = 0; valid && i < rec->bone_count; ++i) valid = finite_transform(frame.bones[item.bone_offset + i]);
    const bool use_world = (rec->flags & AGES_CLOTH_INSTANCE_WORLD_COLLISION) != 0;
    const uint32_t world_count = !use_world ? 0
        : (item.world_collider_count > kMaxWorldPerItem ? kMaxWorldPerItem : item.world_collider_count);
    for (uint32_t i = 0; valid && i < world_count; ++i)
        valid = validate_collider(frame.world_colliders[item.world_collider_offset + i], rec->bone_count, true) == AGES_OK;
    if (!valid) {
        if (result) result->result = AGES_ERR_INVALID_ARG;
        return AGES_ERR_INVALID_ARG;
    }

    const Units& u = ctx.units;
    for (uint32_t i = 0; i < rec->bone_count; ++i) rec->bone_scratch[i] = u.transform_in(frame.bones[item.bone_offset + i]);

    Instance& sim = rec->sim;
    StepInput in = {};
    in.component_to_world = u.transform_in(item.component_to_world);
    in.bone_transforms = rec->bone_scratch.data();
    in.bone_count = int32_t(rec->bone_count);

    uint32_t requested = (item.flags & AGES_CLOTH_STEP_TELEPORT_RESET) ? 2u
        : ((item.flags & AGES_CLOTH_STEP_TELEPORT) ? 1u : 0u);
    // Disabled for more than one step: restart from the animation pose (ages_cloth.h).
    if (rec->disabled_steps > 1) requested = 2;
    rec->disabled_steps = 0;

    FrameRuleInput rules;
    rules.dt = item.dt;
    rules.max_dt = frame.max_dt;
    rules.velocity_scale = item.velocity_scale;
    rules.requested_teleport = requested;
    const RigidTransform3 reference = reference_transform(sim, in);
    if (sim.has_state) {
        rules.previous_reference = &sim.reference_transform;
        rules.current_reference = &reference;
    }
    rules.distance_threshold = u.length_in(rec->teleport_distance);
    rules.rotation_threshold = Real(rec->teleport_rotation);
    rules.reset_after_teleport = (rec->flags & AGES_CLOTH_INSTANCE_RESET_AFTER_TELEPORT) != 0;
    const FrameRuleOutput ruled = apply_frame_rules(rules);

    in.teleport = ruled.teleport;
    in.delta_time = (item.flags & AGES_CLOTH_STEP_NO_SIMULATE) ? Real(0) : Real(ruled.delta_time);
    in.velocity_scale = Real(ruled.velocity_scale);

    const ages_cloth_config& cfg = rec->config;
    in.world_gravity = cfg.use_gravity_override ? u.vec_in(cfg.gravity) : u.vec_in(item.gravity) * Real(cfg.gravity_scale);
    in.wind_velocity = u.vec_in(item.wind_velocity);
    in.wind_density = Units::fluid_density_in(kAirDensity);
    in.write_debug = (frame.flags & AGES_CLOTH_FRAME_RECORD_DEBUG) ? 1u : 0u;

    uint32_t flags = 0;
    if (rec->collision && world_count) {
        RigidTransform3 world_to_solver = RigidTransform3::identity();
        const Real inv_scale = Real(1) / solver_scale(in.component_to_world);
        if (cfg.use_local_space_simulation) world_to_solver.translation = -in.component_to_world.translation * inv_scale;
        world_to_solver.scale = Vec3(inv_scale);
        const WorldColliders world = collision_convert_world(
            *rec->collision, frame.world_colliders + item.world_collider_offset, world_count, world_to_solver);
        in.world_collider_shapes = world.shapes;
        in.world_collider_transforms = world.transforms;
        in.world_collider_count = world.count;
        if (world.clamped) flags |= AGES_CLOTH_STATE_WORLD_COLLIDERS_CLAMPED;
    }
    if (use_world && item.world_collider_count > kMaxWorldPerItem) flags |= AGES_CLOTH_STATE_WORLD_COLLIDERS_CLAMPED;

    const Parallel serial = {nullptr, 0, 0};
    StepOutput out;
    instance_step(sim, in, (rec->flags & AGES_CLOTH_INSTANCE_SERIAL) ? serial : par, out);
    if (rec->lod_changed) {
        flags |= AGES_CLOTH_STATE_LOD_CHANGED;
        rec->lod_changed = 0;
    }
    sim.state_flags |= flags;
    if (result) {
        const Real scale = solver_scale(sim.component_to_world);
        result->bounds_min = u.vec_out(out.bounds.min * scale + sim.local_space_location);
        result->bounds_max = u.vec_out(out.bounds.max * scale + sim.local_space_location);
        result->flags = sim.state_flags | AGES_CLOTH_STATE_ENABLED;
        result->iterations_used = uint32_t(out.iterations);
        result->substeps_used = uint32_t(out.substeps);
        result->result = AGES_OK;
    }
    return AGES_OK;
}

// ---- debug lines -------------------------------------------------------------

struct Lines {
    const Units* units;
    Vec3 origin;
    Real scale;
    ages_cloth_debug_line* out;
    uint32_t capacity;
    uint32_t count;
    uint32_t color;
    void add(const Vec3& a, const Vec3& b, uint32_t what)
    {
        if (count < capacity) {
            ages_cloth_debug_line& l = out[count];
            l.a = units->vec_out(a * scale + origin);
            l.b = units->vec_out(b * scale + origin);
            l.color = color;
            l.what = what;
        }
        ++count;
    }
};

void collision_line(void* user, const Vec3& a, const Vec3& b, uint32_t what)
{
    Lines& lines = *static_cast<Lines*>(user);
    lines.color = 0xFFFF8000u;
    lines.add(a, b, what);
}

}  // namespace

ages_result AGES_CALL api_step_range(ages_plugin_ctx* ctx, const ages_cloth_step_frame* frame, uint32_t begin,
                                     uint32_t end, uint32_t)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_frame(frame);
    if (r != AGES_OK) return r;
    if (begin > end || end > frame->item_count) return AGES_ERR_INVALID_ARG;
    const Parallel serial = {nullptr, 0, 0};
    for (uint32_t i = begin; i < end; ++i) step_item(*ctx, *frame, i, serial);   // per-item errors go to results
    return AGES_OK;
}

ages_result AGES_CALL api_step(ages_plugin_ctx* ctx, const ages_cloth_step_frame* frame)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_frame(frame);
    if (r != AGES_OK) return r;
    // An instance appears at most once: two items of one instance would race.
    const uint64_t stamp = ++ctx->frame_counter;
    for (uint32_t i = 0; i < frame->item_count; ++i) {
        InstanceRecord* rec = ctx->find_instance(frame->items[i].instance.id);
        if (!rec) continue;
        if (rec->frame_stamp == stamp) return AGES_ERR_INVALID_ARG;
        rec->frame_stamp = stamp;
    }
    const ages_host_api* host = ctx->host.api();
    const uint32_t allowed = ctx->host.frame_parallel() && host->parallel_for ? 1u : 0u;
    if (allowed && frame->item_count >= 2) {
        // Fan out over the items; each cloth then runs serially (no nested parallel_for).
        struct Ctx { ages_plugin_ctx* ctx; const ages_cloth_step_frame* frame; } c = {ctx, frame};
        const Parallel items = {host, allowed, 2};
        parallel_chunks(items, frame->item_count, 1,
                        [](void* user, uint32_t, uint32_t begin, uint32_t end, uint32_t) {
                            const Ctx& x = *static_cast<const Ctx*>(user);
                            const Parallel serial = {nullptr, 0, 0};
                            for (uint32_t i = begin; i < end; ++i) step_item(*x.ctx, *x.frame, i, serial);
                        }, &c);
    } else {
        const Parallel par = {allowed ? host : nullptr, allowed, kMinParallelParticles};
        for (uint32_t i = 0; i < frame->item_count; ++i) step_item(*ctx, *frame, i, par);
    }
    return AGES_OK;
}

ages_result AGES_CALL api_debug_lines(ages_plugin_ctx* ctx, ages_cloth_instance instance, uint32_t what,
                                      ages_cloth_debug_line* out_lines, uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out_lines)) return AGES_ERR_INVALID_ARG;
    const InstanceRecord* rec = ctx->find_instance(instance.id);
    if (!rec) return AGES_ERR_INVALID_HANDLE;
    const Instance& sim = rec->sim;
    Lines lines = {&ctx->units, sim.local_space_location, solver_scale(sim.component_to_world), out_lines, capacity, 0, 0};
    const LodView& lod = *sim.lod;
    const int32_t n = sim.particle_count();
    if (what & AGES_CLOTH_DEBUG_MESH) {
        lines.color = 0xFF40C0FFu;
        for (int32_t t = 0; t < lod.mesh.elements.count; ++t)
            for (int e = 0; e < 3; ++e)
                lines.add(sim.x[uint32_t(lod.mesh.elements[t].v[e])], sim.x[uint32_t(lod.mesh.elements[t].v[(e + 1) % 3])],
                          AGES_CLOTH_DEBUG_MESH);
    }
    const View<const Real> max_distance = lod.map(AGES_CLOTH_MAP_MAX_DISTANCE);
    const View<const Real> backstop = lod.map(AGES_CLOTH_MAP_BACKSTOP_RADIUS);
    for (int32_t i = 0; i < n; ++i) {
        const uint32_t k = uint32_t(i);
        const Vec3 p = sim.x[k];
        const Vec3 anim = sim.animation_positions[k];
        if (what & AGES_CLOTH_DEBUG_NORMALS) {
            lines.color = 0xFF00FF00u;
            lines.add(p, p + sim.normals[k] * Real(2), AGES_CLOTH_DEBUG_NORMALS);
        }
        if ((what & AGES_CLOTH_DEBUG_MAX_DISTANCE) && max_distance.count == n) {
            lines.color = 0xFFFFFF00u;
            lines.add(anim, anim + sim.animation_normals[k] * max_distance[i], AGES_CLOTH_DEBUG_MAX_DISTANCE);
        }
        if ((what & AGES_CLOTH_DEBUG_BACKSTOP) && backstop.count == n) {
            lines.color = 0xFFFF0000u;
            lines.add(anim, anim - sim.animation_normals[k] * backstop[i], AGES_CLOTH_DEBUG_BACKSTOP);
        }
        if (what & AGES_CLOTH_DEBUG_ANIM_DRIVE) {
            lines.color = 0xFFFF00FFu;
            lines.add(p, anim, AGES_CLOTH_DEBUG_ANIM_DRIVE);
        }
    }
    if (what & AGES_CLOTH_DEBUG_TETHERS) {
        lines.color = 0xFF808080u;
        for (int32_t i = 0; i < lod.tethers.count; ++i)
            lines.add(sim.x[uint32_t(lod.tethers[i].kinematic)], sim.x[uint32_t(lod.tethers[i].dynamic)],
                      AGES_CLOTH_DEBUG_TETHERS);
    }
    if (what & AGES_CLOTH_DEBUG_REFERENCE) {
        lines.color = 0xFFFFFFFFu;
        const Vec3 at = (sim.reference_transform.translation - sim.local_space_location) * (Real(1) / lines.scale);
        lines.add(at, at + sim.applied_velocity * Real(0.1), AGES_CLOTH_DEBUG_REFERENCE);
    }
    if (what & AGES_CLOTH_DEBUG_PINS) {
        const Runtime& rt = rec->runtime;
        for (uint32_t i = 0; i < rt.pins.size(); ++i) {
            const RuntimePin& pin = rt.pins[i];
            if (pin.desc.particle >= uint32_t(n)) continue;
            lines.color = pin.state == AGES_CLOTH_PIN_STATE_HOLDING ? 0xFF00FFFFu : 0xFF808080u;
            lines.add(sim.x[pin.desc.particle], (pin.target - sim.local_space_location) * (Real(1) / lines.scale),
                      AGES_CLOTH_DEBUG_PINS);
        }
    }
    if (rec->collision) {
        const DebugLineSink sink = {collision_line, &lines};
        collision_debug_lines(*rec->collision, what, sink);
    }
    *out_count = lines.count;
    return AGES_OK;
}

}  // namespace cloth
}  // namespace ages
