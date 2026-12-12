// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// world.cpp - worlds and handles, setup changes, the step pipeline, events and
// the READ calls (DESIGN sections 5 to 6).

#include "world.hpp"

#include <string.h>

#include "desc.hpp"

namespace ages {
namespace vehicle {

namespace {

bool finite(float v) { return __builtin_isfinite(v); }
bool finite3(ages_vec3 v) { return finite(v.x) && finite(v.y) && finite(v.z); }

bool input_ok(const ages_vehicle_input& in)
{
    return finite(in.steering) && finite(in.throttle) && finite(in.brake) && finite(in.handbrake) && finite(in.pitch)
           && finite(in.roll) && finite(in.yaw);
}

bool body_ok(const ages_vehicle_body& b)
{
    const ages_quat q = b.transform.rot;
    const float n = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    return finite(n) && n > 1e-6f && finite3(b.transform.pos) && finite3(b.linear_velocity)
           && finite3(b.angular_velocity) && finite3(b.center_of_mass) && finite(b.mass) && b.mass > 0.0f;
}

// A view of `count` elements of at least `size` bytes each.
bool view_ok(const void* data, uint64_t view_count, uint32_t stride, uint64_t count, size_t size)
{
    return count == 0 || (data && stride >= size && view_count >= count);
}

// Telemetry and wheel states of a vehicle that has not stepped (or was reset).
void rest_outputs(const World& w, Vehicle& v)
{
    SimTelemetry t = {};
    v.sim.telemetry(&t);
    memset(&v.telemetry, 0, sizeof v.telemetry);
    frame_telemetry_to_host(w.frame, t, &v.telemetry);
    v.telemetry.size = sizeof(ages_vehicle_telemetry);
    v.telemetry.version = AGES_VEHICLE_TELEMETRY_VERSION;
    v.telemetry.wheel_count = v.wheel_count;
    v.telemetry.user = v.user;
    SimWheelOut wheels[AGES_VEHICLE_MAX_WHEELS] = {};
    v.sim.wheels(wheels);
    memset(v.wheels, 0, sizeof v.wheels);
    const ages_vec3 origin = { 0.0f, 0.0f, 0.0f };
    for (uint32_t i = 0; i < v.wheel_count; ++i) {
        v.wheels[i] = frame_wheel_to_host(w.frame, origin, wheels[i]);
        // At rest each wheel sits where the setup puts it, whatever the sim reports.
        v.wheels[i].local.pos = v.desc->wheels[i].position;
    }
    memset(&v.force, 0, sizeof v.force);
}

// configure() from a copy of `desc` with its geometry in the vehicle sim frame.
ages_result configure(const World& w, VehicleSim& sim, const ages_vehicle_desc& desc, bool keep_dynamic)
{
    ages_vehicle_desc local;
    ages_vehicle_wheel_desc wheels[AGES_VEHICLE_MAX_WHEELS];
    ages_vehicle_aerofoil_desc aerofoils[AGES_VEHICLE_MAX_AEROFOILS];
    ages_vehicle_thruster_desc thrusters[AGES_VEHICLE_MAX_THRUSTERS];
    frame_desc_to_sim(w.frame, desc, &local, wheels, aerofoils, thrusters);
    return sim.configure(local, keep_dynamic);
}

// A sleeping vehicle is not simulated: what only the physics step produces (the
// wheel states, the torques, the ground flags) stays as last committed. The
// glue's copy is used for that, because it is part of the state blob and the
// sim's own cache is not, so a loaded vehicle reads the same as one that was
// never saved.
void hold_asleep_telemetry(const ages_vehicle_telemetry& committed, ages_vehicle_telemetry* out)
{
    constexpr uint32_t kGround = AGES_VEHICLE_TELEMETRY_IN_AIR | AGES_VEHICLE_TELEMETRY_ALL_GROUNDED;
    out->engine_torque = committed.engine_torque;
    out->transmission_torque = committed.transmission_torque;
    out->flags = (out->flags & ~kGround) | (committed.flags & kGround);
}

// ---- worlds ------------------------------------------------------------------

ages_result AGES_CALL world_create(ages_plugin_ctx* ctx, const ages_vehicle_world_desc* desc,
                                   ages_vehicle_world* out_world)
{
    if (!ctx || !desc || !out_world) return AGES_ERR_INVALID_ARG;
    if (desc->size < sizeof(ages_vehicle_world_desc) || desc->version != AGES_VEHICLE_WORLD_DESC_VERSION
        || desc->flags != 0)
        return AGES_ERR_INVALID_ARG;
    Frame frame;
    if (!frame_from_space(desc->space, &frame)) return AGES_ERR_INVALID_ARG;
    uint32_t vehicles = desc->vehicle_capacity ? desc->vehicle_capacity : 64;
    if (vehicles > AGES_VEHICLE_MAX_VEHICLES) vehicles = AGES_VEHICLE_MAX_VEHICLES;
    uint32_t wheels = desc->wheel_capacity ? desc->wheel_capacity : vehicles * 4;
    if (wheels > kMaxWheelCapacity) wheels = kMaxWheelCapacity;
    uint32_t events = desc->event_capacity ? desc->event_capacity : 4096;
    if (events > kMaxEventCapacity) events = kMaxEventCapacity;
    World* world = world_new(ctx->host, frame, vehicles, wheels, events);
    if (!world) return AGES_ERR_OUT_OF_MEMORY;
    const uint64_t id = ctx->pool.alloc();
    const uint32_t index = HandlePool::index(id);
    if (id == AGES_NULL_ID || (index >= ctx->worlds.size() && !ctx->worlds.resize(index + 1))) {
        if (id != AGES_NULL_ID) ctx->pool.free(id);
        ctx->host.destroy(world);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->worlds[index] = world;
    out_world->id = id;
    return AGES_OK;
}

ages_result AGES_CALL world_destroy(ages_plugin_ctx* ctx, ages_vehicle_world handle)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(handle);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    ctx->worlds[HandlePool::index(handle.id)] = nullptr;
    ctx->pool.free(handle.id);
    ctx->host.destroy(w);
    return AGES_OK;
}

ages_result AGES_CALL desc_defaults(ages_plugin_ctx* ctx, int32_t kind, void* out, uint32_t out_size)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    return sim_desc_defaults(kind, out, out_size);
}

// ---- vehicles ----------------------------------------------------------------

// The world and vehicle of a MAIN call that changes a vehicle.
ages_result mutable_vehicle(ages_plugin_ctx* ctx, ages_vehicle_world world, ages_vehicle_handle vehicle, World** out_w,
                            Vehicle** out_v)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (w->stepping) return AGES_ERR_STATE;
    Vehicle* v = w->vehicle(vehicle.id);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    *out_w = w;
    *out_v = v;
    return AGES_OK;
}

ages_result AGES_CALL vehicle_create(ages_plugin_ctx* ctx, ages_vehicle_world world, const ages_vehicle_desc* desc,
                                     uint64_t user, ages_vehicle_handle* out_vehicle)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (w->stepping) return AGES_ERR_STATE;
    if (!desc || !out_vehicle || !desc_valid(*desc)) return AGES_ERR_INVALID_ARG;
    ages_vehicle_desc* copy = desc_copy(ctx->host, *desc);
    if (!copy) return AGES_ERR_OUT_OF_MEMORY;
    Vehicle* v = nullptr;
    const ages_result r = vehicle_new(*w, copy, user, &v);
    if (r != AGES_OK) return r;
    const uint64_t id = w->pool.alloc();
    const uint32_t index = HandlePool::index(id);
    if (id == AGES_NULL_ID || (index >= w->vehicles.size() && !w->vehicles.resize(index + 1))) {
        if (id != AGES_NULL_ID) w->pool.free(id);
        ctx->host.destroy(v);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    w->vehicles[index] = v;
    out_vehicle->id = id;
    return AGES_OK;
}

ages_result AGES_CALL vehicle_destroy(ages_plugin_ctx* ctx, ages_vehicle_world world, ages_vehicle_handle vehicle)
{
    World* w;
    Vehicle* v;
    const ages_result r = mutable_vehicle(ctx, world, vehicle, &w, &v);
    if (r != AGES_OK) return r;
    w->vehicles[HandlePool::index(vehicle.id)] = nullptr;
    w->pool.free(vehicle.id);
    ctx->host.destroy(v);
    return AGES_OK;
}

ages_result AGES_CALL vehicle_set_desc(ages_plugin_ctx* ctx, ages_vehicle_world world, ages_vehicle_handle vehicle,
                                       const ages_vehicle_desc* desc)
{
    World* w;
    Vehicle* v;
    ages_result r = mutable_vehicle(ctx, world, vehicle, &w, &v);
    if (r != AGES_OK) return r;
    if (!desc || !desc_valid(*desc)) return AGES_ERR_INVALID_ARG;
    ages_vehicle_desc* copy = desc_copy(ctx->host, *desc);
    if (!copy) return AGES_ERR_OUT_OF_MEMORY;
    r = configure(*w, v->sim, *copy, true);
    if (r != AGES_OK) {
        ctx->host.free(copy);
        return r;
    }
    ctx->host.free(v->desc);
    v->desc = copy;
    const uint32_t wheels = v->sim.wheel_count();
    if (wheels != v->wheel_count) {
        v->wheel_count = wheels;
        rest_outputs(*w, *v);
    }
    return AGES_OK;
}

ages_result AGES_CALL vehicle_reset(ages_plugin_ctx* ctx, ages_vehicle_world world, ages_vehicle_handle vehicle)
{
    World* w;
    Vehicle* v;
    const ages_result r = mutable_vehicle(ctx, world, vehicle, &w, &v);
    if (r != AGES_OK) return r;
    v->sim.reset();
    rest_outputs(*w, *v);
    return AGES_OK;
}

ages_result AGES_CALL vehicle_set_wheel_torques(ages_plugin_ctx* ctx, ages_vehicle_world world,
                                                ages_vehicle_handle vehicle, const float* drive_torques,
                                                const float* brake_torques, uint32_t count)
{
    World* w;
    Vehicle* v;
    const ages_result r = mutable_vehicle(ctx, world, vehicle, &w, &v);
    if (r != AGES_OK) return r;
    if (count != v->wheel_count) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i)
        if ((drive_torques && !finite(drive_torques[i])) || (brake_torques && !finite(brake_torques[i])))
            return AGES_ERR_INVALID_ARG;
    v->sim.set_external_torques(drive_torques, brake_torques);
    return AGES_OK;
}

// ---- step --------------------------------------------------------------------

ages_result AGES_CALL step_begin(ages_plugin_ctx* ctx, ages_vehicle_world world, const ages_vehicle_step_desc* step,
                                 uint32_t* out_first_wheel, uint32_t* out_wheel_total)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (!step || !out_wheel_total || step->size < sizeof(ages_vehicle_step_desc)
        || step->version != AGES_VEHICLE_STEP_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    const uint32_t count = step->count;
    if (!(step->dt > 0.0f) || !finite(step->dt) || !finite3(step->gravity) || count > AGES_VEHICLE_MAX_VEHICLES
        || (count && (!step->vehicles || !step->inputs || !step->bodies)))
        return AGES_ERR_INVALID_ARG;

    // Check every slot before touching any vehicle.
    if (++w->stamp == 0) {
        for (uint32_t i = 0; i < w->pool.size(); ++i)
            w->vehicles[w->pool.index_at(i)]->stamp = 0;
        w->stamp = 1;
    }
    uint32_t wheel_total = 0;
    for (uint32_t i = 0; i < count; ++i) {
        Vehicle* v = w->vehicle(step->vehicles[i].id);
        if (!v) return AGES_ERR_INVALID_HANDLE;
        if (v->stamp == w->stamp || !input_ok(step->inputs[i]) || !body_ok(step->bodies[i]))
            return AGES_ERR_INVALID_ARG;
        v->stamp = w->stamp;
        wheel_total += v->wheel_count;
    }
    if (!w->slots.resize(count > w->slots.size() ? count : w->slots.size()) || !w->pending.resize(wheel_total))
        return AGES_ERR_OUT_OF_MEMORY;

    if (w->stepping) ctx->host.logf(AGES_LOG_WARN, "vehicle", "step_begin: the previous step was never ended");
    const SimVec3 gravity = frame_gravity_to_sim(w->frame, step->gravity);
    uint32_t first = 0;
    for (uint32_t i = 0; i < count; ++i) {
        Slot& s = w->slots[i];
        memset(static_cast<void*>(&s), 0, sizeof s);
        s.handle = step->vehicles[i].id;
        s.vehicle = w->vehicle(s.handle);
        s.first_wheel = first;
        s.wheel_count = s.vehicle->wheel_count;
        s.origin = step->bodies[i].transform.pos;
        s.phase = kSlotBegun;
        if (out_first_wheel) out_first_wheel[i] = first;
        first += s.wheel_count;
        s.vehicle->sim.begin(step->dt, gravity, frame_body_to_sim(w->frame, step->bodies[i]), step->inputs[i]);
    }
    w->slot_count = count;
    w->wheel_total = wheel_total;
    w->stepping = true;
    *out_wheel_total = wheel_total;
    return AGES_OK;
}

// RANGE preconditions shared by both calls.
ages_result range_world(ages_plugin_ctx* ctx, ages_vehicle_world world, uint32_t begin, uint32_t end, World** out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (!w->stepping) return AGES_ERR_STATE;
    if (begin > end || end > w->slot_count) return AGES_ERR_INVALID_ARG;
    *out = w;
    return AGES_OK;
}

ages_result AGES_CALL wheel_queries_range(ages_plugin_ctx* ctx, ages_vehicle_world world, uint32_t begin, uint32_t end,
                                          const ages_view* queries)
{
    World* w;
    const ages_result r = range_world(ctx, world, begin, end, &w);
    if (r != AGES_OK) return r;
    if (!queries
        || !view_ok(queries->data, queries->count, queries->stride, w->wheel_total, sizeof(ages_vehicle_wheel_query)))
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = begin; i < end; ++i)
        if (w->slots[i].phase == kSlotSimulated) return AGES_ERR_STATE;
    uint8_t* out = static_cast<uint8_t*>(queries->data);
    for (uint32_t i = begin; i < end; ++i) {
        Slot& s = w->slots[i];
        SimQuery sim[AGES_VEHICLE_MAX_WHEELS] = {};
        s.vehicle->sim.queries(sim);
        for (uint32_t k = 0; k < s.wheel_count; ++k) {
            const ages_vehicle_wheel_query q = frame_query_to_host(w->frame, s.origin, sim[k]);
            memcpy(out + uint64_t(s.first_wheel + k) * queries->stride, &q, sizeof q);
        }
        s.phase = kSlotQueried;
    }
    return AGES_OK;
}

ages_result AGES_CALL simulate_range(ages_plugin_ctx* ctx, ages_vehicle_world world, uint32_t begin, uint32_t end,
                                     const ages_cview* hits, const ages_view* forces, const ages_view* wheels)
{
    World* w;
    const ages_result r = range_world(ctx, world, begin, end, &w);
    if (r != AGES_OK) return r;
    if (!hits || !forces
        || !view_ok(hits->data, hits->count, hits->stride, w->wheel_total, sizeof(ages_vehicle_wheel_hit))
        || !view_ok(forces->data, forces->count, forces->stride, end, sizeof(ages_vehicle_body_force)))
        return AGES_ERR_INVALID_ARG;
    const bool want_wheels = wheels && wheels->data;
    if (want_wheels
        && !view_ok(wheels->data, wheels->count, wheels->stride, w->wheel_total, sizeof(ages_vehicle_wheel_state)))
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = begin; i < end; ++i)
        if (w->slots[i].phase != kSlotQueried) return AGES_ERR_STATE;

    const uint8_t* in = static_cast<const uint8_t*>(hits->data);
    for (uint32_t i = begin; i < end; ++i) {
        Slot& s = w->slots[i];
        SimHit sim_hits[AGES_VEHICLE_MAX_WHEELS] = {};
        for (uint32_t k = 0; k < s.wheel_count; ++k) {
            ages_vehicle_wheel_hit hit;
            memcpy(&hit, in + uint64_t(s.first_wheel + k) * hits->stride, sizeof hit);
            sim_hits[k] = frame_hit_to_sim(w->frame, s.origin, hit);
        }
        SimForces sim_forces = {};
        SimWheelOut sim_wheels[AGES_VEHICLE_MAX_WHEELS] = {};
        VehicleSim& sim = s.vehicle->sim;
        sim.simulate(sim_hits, &sim_forces, sim_wheels);
        s.events = sim.events();
        SimTelemetry t = {};
        sim.telemetry(&t);
        s.force = frame_forces_to_host(w->frame, sim_forces);
        frame_telemetry_to_host(w->frame, t, &s.telemetry);
        s.telemetry.size = sizeof(ages_vehicle_telemetry);
        s.telemetry.version = AGES_VEHICLE_TELEMETRY_VERSION;
        s.telemetry.wheel_count = s.wheel_count;
        s.telemetry.user = s.vehicle->user;
        const bool asleep = (sim_forces.flags & AGES_VEHICLE_FORCE_ASLEEP) != 0;
        if (asleep) hold_asleep_telemetry(s.vehicle->telemetry, &s.telemetry);
        memcpy(static_cast<uint8_t*>(forces->data) + uint64_t(i) * forces->stride, &s.force, sizeof s.force);
        for (uint32_t k = 0; k < s.wheel_count; ++k) {
            const uint32_t at = s.first_wheel + k;
            w->pending[at] = asleep ? s.vehicle->wheels[k] : frame_wheel_to_host(w->frame, s.origin, sim_wheels[k]);
            if (want_wheels)
                memcpy(static_cast<uint8_t*>(wheels->data) + uint64_t(at) * wheels->stride, &w->pending[at],
                       sizeof(ages_vehicle_wheel_state));
        }
        s.phase = kSlotSimulated;
    }
    return AGES_OK;
}

// Queue the events of one slot. Call before its wheel states are committed:
// an ending contact reports the surface the wheel was on.
void queue_events(World& w, const Slot& s, bool* dropped)
{
    const Vehicle& v = *s.vehicle;
    ages_vehicle_event e = {};
    e.vehicle.id = s.handle;
    e.user = v.user;
    if (s.events.from_gear != s.events.to_gear) {
        e.kind = AGES_VEHICLE_EVENT_GEAR_CHANGED;
        e.from_gear = s.events.from_gear;
        e.to_gear = s.events.to_gear;
        w.push_event(e, dropped);
        e.from_gear = e.to_gear = 0;
    }
    for (uint32_t k = 0; k < s.wheel_count; ++k) {
        e.wheel = k;
        if (s.events.contact_end_mask & (1u << k)) {
            e.kind = AGES_VEHICLE_EVENT_WHEEL_CONTACT_END;
            e.surface = v.wheels[k].surface;
            w.push_event(e, dropped);
        }
        if (s.events.contact_begin_mask & (1u << k)) {
            e.kind = AGES_VEHICLE_EVENT_WHEEL_CONTACT_BEGIN;
            e.surface = w.pending[s.first_wheel + k].surface;
            w.push_event(e, dropped);
        }
    }
    e.wheel = 0;
    e.surface = 0;
    if (s.events.slept) {
        e.kind = AGES_VEHICLE_EVENT_SLEEP;
        w.push_event(e, dropped);
    }
    if (s.events.woke) {
        e.kind = AGES_VEHICLE_EVENT_WAKE;
        w.push_event(e, dropped);
    }
}

ages_result AGES_CALL step_end(ages_plugin_ctx* ctx, ages_vehicle_world world)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (!w->stepping) return AGES_ERR_STATE;
    for (uint32_t i = 0; i < w->slot_count; ++i)
        if (w->slots[i].phase != kSlotSimulated) return AGES_ERR_STATE;
    bool dropped = false;
    for (uint32_t i = 0; i < w->slot_count; ++i) {
        const Slot& s = w->slots[i];
        Vehicle& v = *s.vehicle;
        queue_events(*w, s, &dropped);
        v.force = s.force;
        v.telemetry = s.telemetry;
        for (uint32_t k = 0; k < s.wheel_count; ++k)
            v.wheels[k] = w->pending[s.first_wheel + k];
    }
    w->stepping = false;
    if (dropped) ctx->host.logf(AGES_LOG_WARN, "vehicle", "event queue full; dropped the oldest events");
    return AGES_OK;
}

// ---- reads -------------------------------------------------------------------

ages_result read_vehicle(ages_plugin_ctx* ctx, ages_vehicle_world world, ages_vehicle_handle vehicle, Vehicle** out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    *out = w->vehicle(vehicle.id);
    return *out ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

ages_result AGES_CALL vehicle_get_telemetry(ages_plugin_ctx* ctx, ages_vehicle_world world, ages_vehicle_handle vehicle,
                                            ages_vehicle_telemetry* out)
{
    Vehicle* v;
    const ages_result r = read_vehicle(ctx, world, vehicle, &v);
    if (r != AGES_OK) return r;
    if (!out || out->size < sizeof(ages_vehicle_telemetry) || out->version != AGES_VEHICLE_TELEMETRY_VERSION)
        return AGES_ERR_INVALID_ARG;
    *out = v->telemetry;
    return AGES_OK;
}

ages_result AGES_CALL vehicle_get_wheels(ages_plugin_ctx* ctx, ages_vehicle_world world, ages_vehicle_handle vehicle,
                                         ages_vehicle_wheel_state* out_wheels, uint32_t capacity, uint32_t* out_count)
{
    Vehicle* v;
    const ages_result r = read_vehicle(ctx, world, vehicle, &v);
    if (r != AGES_OK) return r;
    if (!out_count) return AGES_ERR_INVALID_ARG;
    *out_count = v->wheel_count;
    if (capacity < v->wheel_count) return AGES_ERR_BUFFER_TOO_SMALL;
    if (v->wheel_count && !out_wheels) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < v->wheel_count; ++i)
        out_wheels[i] = v->wheels[i];
    return AGES_OK;
}

ages_result AGES_CALL events_drain(ages_plugin_ctx* ctx, ages_vehicle_world world, ages_vehicle_event* out_events,
                                   uint32_t capacity, uint32_t* out_count)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (!out_count || (capacity && !out_events)) return AGES_ERR_INVALID_ARG;
    const uint32_t n = w->ring_count < capacity ? w->ring_count : capacity;
    for (uint32_t i = 0; i < n; ++i)
        out_events[i] = w->event_at(i);
    w->ring_head = (w->ring_head + n) % w->event_capacity;
    w->ring_count -= n;
    *out_count = n;
    return AGES_OK;
}

} // namespace

const ages_vehicle_api kApi = {
    sizeof(ages_vehicle_api), AGES_VEHICLE_API_MINOR,
    world_create, world_destroy, desc_defaults, vehicle_create, vehicle_destroy, vehicle_set_desc, vehicle_reset,
    vehicle_set_wheel_torques, step_begin, wheel_queries_range, simulate_range, step_end, vehicle_get_telemetry,
    vehicle_get_wheels, events_drain,
};

World::~World()
{
    // A state_load that ran out of memory can leave `vehicles` shorter than the
    // pool it had just loaded.
    for (uint32_t i = 0; i < pool.size(); ++i)
        if (pool.index_at(i) < vehicles.size()) host.destroy(vehicles[pool.index_at(i)]);
}

void World::push_event(const ages_vehicle_event& e, bool* dropped)
{
    if (ring_count == event_capacity) {
        ring_head = (ring_head + 1) % event_capacity;
        --ring_count;
        *dropped = true;
    }
    ring[(ring_head + ring_count) % event_capacity] = e;
    ++ring_count;
}

World* world_new(Host host, const Frame& frame, uint32_t vehicle_capacity, uint32_t wheel_capacity,
                 uint32_t event_capacity)
{
    World* w = host.create<World>(host, frame);
    if (!w) return nullptr;
    w->vehicle_capacity = vehicle_capacity;
    w->wheel_capacity = wheel_capacity;
    w->event_capacity = event_capacity;
    if (!w->ring.resize(event_capacity) || !w->slots.reserve(vehicle_capacity)
        || !w->pending.reserve(wheel_capacity)) {
        host.destroy(w);
        return nullptr;
    }
    return w;
}

ages_result vehicle_new(World& world, ages_vehicle_desc* desc, uint64_t user, Vehicle** out)
{
    *out = nullptr;
    Vehicle* v = world.host.create<Vehicle>(world.host);
    if (!v) {
        world.host.free(desc);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    v->desc = desc;
    v->user = user;
    const ages_result r = configure(world, v->sim, *desc, false);
    if (r != AGES_OK) {
        world.host.destroy(v);
        return r;
    }
    v->wheel_count = v->sim.wheel_count();
    rest_outputs(world, *v);
    *out = v;
    return AGES_OK;
}

} // namespace vehicle
} // namespace ages

void ages_plugin_ctx::clear_state()
{
    for (uint32_t i = 0; i < pool.size(); ++i) {
        const uint32_t index = pool.index_at(i);
        if (index >= worlds.size()) continue; // as in ~World
        host.destroy(worlds[index]);
        worlds[index] = nullptr;
    }
    pool.clear();
}
