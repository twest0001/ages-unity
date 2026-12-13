// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// API minor 1 entry points: runtime pins, pin readback, tearing, tear replay and
// particle write. Validation and unit conversion around src/runtime.cpp.
#include <string.h>

#include "context.hpp"

namespace ages {
namespace cloth {

namespace {

bool fin(float f) { return __builtin_isfinite(f); }

constexpr uint32_t kPinFlags = AGES_CLOTH_PIN_ENABLED | AGES_CLOTH_PIN_TELEPORT | AGES_CLOTH_PIN_REARM;

ages_result check_pin(const ages_cloth_pin& p, uint32_t particles)
{
    if ((p.flags & ~kPinFlags) || p.particle >= particles || !finite3(p.target) || !fin(p.strength) || !(p.strength > 0.f)
        || p.strength > 1.f || !fin(p.max_distance) || p.max_distance < 0.f || !fin(p.break_force) || p.break_force < 0.f)
        return AGES_ERR_INVALID_ARG;
    return AGES_OK;
}

// Internal world (cm) -> host world.
ages_vec3 world_out(const Units& u, const Instance& sim, const Vec3& p)
{
    return u.vec_out(p * solver_scale(sim.component_to_world) + sim.local_space_location);
}

}  // namespace

void pin_from_desc(const Units& u, RuntimePin& pin, const ages_cloth_pin& d)
{
    pin.desc = d;
    pin.target = u.vec_in(d.target);
    pin.strength = Real(d.strength);
    pin.max_distance = u.length_in(d.max_distance);
    pin.break_force = u.length_in(d.break_force);   // kg L / s^2 -> kg cm / s^2
}

ages_result check_pin_desc(const ages_cloth_pin& p, uint32_t particles) { return check_pin(p, particles); }

ages_result AGES_CALL api_instance_set_pins(ages_plugin_ctx* ctx, ages_cloth_instance instance, const ages_cloth_pin* pins,
                                            uint32_t count)
{
    if (!ctx || (count && !pins) || count > AGES_CLOTH_MAX_PINS) return AGES_ERR_INVALID_ARG;
    InstanceRecord* rec = ctx->find_instance(instance.id);
    if (!rec) return AGES_ERR_INVALID_HANDLE;
    const uint32_t particles = uint32_t(rec->sim.particle_count());
    for (uint32_t i = 0; i < count; ++i) {
        const ages_result r = check_pin(pins[i], particles);
        if (r != AGES_OK) return r;
    }
    Runtime& rt = rec->runtime;
    const uint32_t old = rt.pins.size();
    if (count > old && !rt.pins.resize(count)) return AGES_ERR_OUT_OF_MEMORY;
    if (count < old) rt.pins.resize(count);
    const Units& u = ctx->units;
    for (uint32_t i = 0; i < count; ++i) {
        RuntimePin& pin = rt.pins[i];
        const ages_cloth_pin& d = pins[i];
        const bool same = i < old && pin.desc.particle == d.particle;
        const Vec3 target = u.vec_in(d.target);
        if (!same) {
            memset(static_cast<void*>(&pin), 0, sizeof pin);
            pin.previous = target;
        }
        if (d.flags & AGES_CLOTH_PIN_TELEPORT) pin.previous = target;
        if (d.flags & AGES_CLOTH_PIN_REARM) pin.broken = 0;
        pin_from_desc(u, pin, d);
        // A slot that was off and is switched on starts at its target.
        if (same && !(pin.state & (AGES_CLOTH_PIN_STATE_HOLDING | AGES_CLOTH_PIN_STATE_BROKE)) && !pin.broken)
            pin.previous = target;
    }
    runtime_refresh_pins(rt, rec->sim);
    rec->sim.runtime = &rt;
    return AGES_OK;
}

ages_result AGES_CALL api_instance_read_pins(ages_plugin_ctx* ctx, ages_cloth_instance instance, ages_cloth_pin_state* out,
                                             uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const InstanceRecord* rec = ctx->find_instance(instance.id);
    if (!rec) return AGES_ERR_INVALID_HANDLE;
    const Runtime& rt = rec->runtime;
    const Instance& sim = rec->sim;
    const uint32_t n = rt.pins.size();
    *out_count = n;
    const uint32_t write = n < capacity ? n : capacity;
    const Units& u = ctx->units;
    for (uint32_t i = 0; i < write; ++i) {
        const RuntimePin& pin = rt.pins[i];
        ages_cloth_pin_state s = {};
        s.force = u.vec_out(pin.force);
        s.peak = u.length_out(pin.peak);
        s.flags = pin.state;
        if (pin.desc.particle < uint32_t(sim.particle_count()))
            s.position = sim.has_state ? world_out(u, sim, sim.x[pin.desc.particle]) : pin.desc.target;
        out[i] = s;
    }
    return n > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result AGES_CALL api_instance_set_tearing(ages_plugin_ctx* ctx, ages_cloth_instance instance,
                                               const ages_cloth_tearing* t)
{
    if (!ctx || !t || t->size < sizeof(*t) || t->version != AGES_CLOTH_DESC_VERSION || !fin(t->stretch_limit)
        || (t->stretch_limit != 0.f && !(t->stretch_limit > 1.f)) || t->max_per_step > AGES_CLOTH_MAX_TEARS_PER_STEP
        || (t->flags & ~AGES_CLOTH_TEARING_REPAIR))
        return AGES_ERR_INVALID_ARG;
    InstanceRecord* rec = ctx->find_instance(instance.id);
    if (!rec) return AGES_ERR_INVALID_HANDLE;
    Runtime& rt = rec->runtime;
    rt.stretch_limit = Real(t->stretch_limit);
    rt.max_per_step = t->max_per_step ? t->max_per_step : AGES_CLOTH_MAX_TEARS_PER_STEP;
    rec->sim.runtime = &rt;
    if ((rt.stretch_limit > 0 || rt.torn_tris.size()) && !rt.prepared
        && !runtime_prepare_tearing(rt, rec->sim, true))
        return AGES_ERR_OUT_OF_MEMORY;
    if (t->flags & AGES_CLOTH_TEARING_REPAIR) runtime_repair(rt, rec->sim);
    return AGES_OK;
}

ages_result AGES_CALL api_instance_read_tears(ages_plugin_ctx* ctx, ages_cloth_instance instance, uint32_t first,
                                              ages_cloth_tear* out, uint32_t capacity, uint32_t* out_total)
{
    if (!ctx || !out_total || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const InstanceRecord* rec = ctx->find_instance(instance.id);
    if (!rec) return AGES_ERR_INVALID_HANDLE;
    const Array<ages_cloth_tear>& tears = rec->runtime.tears;
    *out_total = tears.size();
    for (uint32_t i = 0; i < capacity && first + i < tears.size(); ++i) out[i] = tears[first + i];
    return AGES_OK;
}

ages_result AGES_CALL api_instance_tear_edges(ages_plugin_ctx* ctx, ages_cloth_instance instance, const uint32_t* pairs,
                                              uint32_t pair_count)
{
    if (!ctx || (pair_count && !pairs)) return AGES_ERR_INVALID_ARG;
    InstanceRecord* rec = ctx->find_instance(instance.id);
    if (!rec) return AGES_ERR_INVALID_HANDLE;
    Runtime& rt = rec->runtime;
    rec->sim.runtime = &rt;
    if (!rt.prepared && !runtime_prepare_tearing(rt, rec->sim, true)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < pair_count; ++i)
        if (!runtime_tear_edge(rt, rec->sim, pairs[i * 2], pairs[i * 2 + 1], 0)) return AGES_ERR_INVALID_ARG;
    return AGES_OK;
}

ages_result AGES_CALL api_instance_write_particles(ages_plugin_ctx* ctx, ages_cloth_instance instance, int32_t space,
                                                   const ages_cview* positions, const ages_cview* velocities)
{
    if (!ctx || !positions || (space != AGES_CLOTH_SPACE_COMPONENT && space != AGES_CLOTH_SPACE_WORLD))
        return AGES_ERR_INVALID_ARG;
    InstanceRecord* rec = ctx->find_instance(instance.id);
    if (!rec) return AGES_ERR_INVALID_HANDLE;
    Instance& sim = rec->sim;
    if (!sim.has_state) return AGES_ERR_STATE;
    const uint32_t n = uint32_t(sim.particle_count());
    const bool with_v = velocities && velocities->count;
    if (positions->count != n || !positions->data || positions->stride < sizeof(ages_vec3)
        || (with_v && (velocities->count != n || !velocities->data || velocities->stride < sizeof(ages_vec3))))
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < n; ++i) {
        ages_vec3 p;
        memcpy(&p, static_cast<const uint8_t*>(positions->data) + size_t(i) * positions->stride, sizeof p);
        if (!finite3(p)) return AGES_ERR_INVALID_ARG;
        if (with_v) {
            memcpy(&p, static_cast<const uint8_t*>(velocities->data) + size_t(i) * velocities->stride, sizeof p);
            if (!finite3(p)) return AGES_ERR_INVALID_ARG;
        }
    }
    const Units& u = ctx->units;
    const RigidTransform3& component = sim.component_to_world;
    const Real inv_scale = Real(1) / solver_scale(component);
    for (uint32_t i = 0; i < n; ++i) {
        if (sim.inv_m[i] == 0) continue;
        ages_vec3 hp;
        memcpy(&hp, static_cast<const uint8_t*>(positions->data) + size_t(i) * positions->stride, sizeof hp);
        Vec3 p = u.vec_in(hp);
        if (space == AGES_CLOTH_SPACE_COMPONENT) p = component.transform_position(p);
        sim.x[i] = (p - sim.local_space_location) * inv_scale;
        sim.p_inv_m[i].p = sim.x[i];
        Vec3 v(0);
        if (with_v) {
            ages_vec3 hv;
            memcpy(&hv, static_cast<const uint8_t*>(velocities->data) + size_t(i) * velocities->stride, sizeof hv);
            v = u.vec_in(hv) * inv_scale;
        }
        sim.v[i] = v;
        sim.v_prev[i] = v;
    }
    return AGES_OK;
}

}  // namespace cloth
}  // namespace ages
