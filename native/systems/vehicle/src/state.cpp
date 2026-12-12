// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// state.cpp - the state blob (DESIGN section 7): VWLD worlds and handle tables,
// VVEH setups, VDYN dynamic state and last outputs, VEVT undrained events.
// Chunks are written and read in that order.

#include <string.h>

#include "desc.hpp"
#include "world.hpp"

namespace ages {
namespace vehicle {

namespace {

constexpr uint32_t kChunkWorlds = AGES_FOURCC('V', 'W', 'L', 'D');
constexpr uint32_t kChunkVehicles = AGES_FOURCC('V', 'V', 'E', 'H');
constexpr uint32_t kChunkDynamic = AGES_FOURCC('V', 'D', 'Y', 'N');
constexpr uint32_t kChunkEvents = AGES_FOURCC('V', 'E', 'V', 'T');
constexpr uint32_t kChunkVersion = 1;

bool finite_all(const float* v, uint32_t n)
{
    for (uint32_t i = 0; i < n; ++i)
        if (!__builtin_isfinite(v[i])) return false;
    return true;
}
bool finite3(ages_vec3 v) { return finite_all(&v.x, 1) && finite_all(&v.y, 1) && finite_all(&v.z, 1); }
bool finite1(float v) { return __builtin_isfinite(v); }

// The dynamic state field by field, in one list for writing and reading.
template <class Io>
bool visit_dynamic(Io& io, SimDynamic& d)
{
    bool ok = io(d.engine_omega) && io(d.current_gear) && io(d.target_gear) && io(d.gear_change_time_left);
    for (float& v : d.smoothed)
        ok = ok && io(v);
    ok = ok && io(d.previous_raw_steering) && io(d.last_local_velocity.x) && io(d.last_local_velocity.y)
         && io(d.last_local_velocity.z) && io(d.sleep_counter) && io(d.asleep) && io(d.transmission_override)
         && io(d.wheel_count);
    if (!ok || d.wheel_count > AGES_VEHICLE_MAX_WHEELS) return false;
    for (uint32_t i = 0; i < d.wheel_count; ++i) {
        SimWheelDynamic& w = d.wheels[i];
        ok = ok && io(w.omega) && io(w.angular_position) && io(w.last_displacement) && io(w.last_spring_length);
        for (float& v : w.averaged_length)
            ok = ok && io(v);
        ok = ok && io(w.averaging_count) && io(w.averaging_num) && io(w.external_drive_torque)
             && io(w.external_brake_torque) && io(w.in_contact) && io(w.surface);
    }
    return ok;
}

struct Writer {
    BlobWriter& w;
    template <class T>
    bool operator()(const T& v) { return w.put(v); }
};

struct Reader {
    BlobReader& r;
    bool finite_floats = true;
    bool operator()(float& v)
    {
        if (r.get(&v) != AGES_OK) return false;
        finite_floats = finite_floats && finite1(v);
        return true;
    }
    template <class T>
    bool operator()(T& v) { return r.get(&v) == AGES_OK; }
};

bool force_ok(const ages_vehicle_body_force& f)
{
    return finite3(f.force) && finite3(f.torque) && finite3(f.angular_acceleration);
}

bool wheel_ok(const ages_vehicle_wheel_state& s)
{
    const float scalars[] = { s.steering_angle, s.angular_position, s.angular_velocity, s.suspension_offset,
                              s.spring_force, s.normalized_suspension_length, s.slip_angle, s.slip_magnitude,
                              s.skid_magnitude, s.drive_torque, s.brake_torque, s.load };
    return finite_all(&s.local.rot.x, 1) && finite_all(&s.local.rot.y, 1) && finite_all(&s.local.rot.z, 1)
           && finite_all(&s.local.rot.w, 1) && finite3(s.local.pos) && finite3(s.local.scale)
           && finite3(s.contact_point) && finite3(s.contact_force) && finite3(s.skid_normal)
           && finite_all(scalars, sizeof scalars / sizeof scalars[0]);
}

bool telemetry_ok(const ages_vehicle_telemetry& t)
{
    const float scalars[] = { t.engine_rpm, t.engine_torque, t.transmission_torque, t.forward_speed,
                              t.forward_acceleration, t.steering, t.throttle, t.brake, t.handbrake, t.pitch,
                              t.roll, t.yaw };
    return t.size == sizeof(ages_vehicle_telemetry) && t.version == AGES_VEHICLE_TELEMETRY_VERSION
           && finite3(t.local_velocity) && finite3(t.local_g_force)
           && finite_all(scalars, sizeof scalars / sizeof scalars[0]);
}

// Vehicles are visited world by world, each in its pool's dense order.
template <class F>
void for_each_vehicle(ages_plugin_ctx* ctx, F&& f)
{
    for (uint32_t i = 0; i < ctx->pool.size(); ++i) {
        World& w = *ctx->worlds[ctx->pool.index_at(i)];
        for (uint32_t k = 0; k < w.pool.size(); ++k)
            f(ctx->pool.id_at(i), w, w.pool.id_at(k), *w.vehicles[w.pool.index_at(k)]);
    }
}

#define GET(v)                                                      \
    do {                                                            \
        if (b.get(&(v)) != AGES_OK) return AGES_ERR_CORRUPT_DATA;   \
    } while (0)

ages_result load_worlds(ages_plugin_ctx* ctx, BlobReader& b)
{
    ages_result r = ctx->pool.load(b);
    if (r != AGES_OK) return r;
    if (ctx->pool.slot_count() > AGES_VEHICLE_MAX_WORLDS) return AGES_ERR_CORRUPT_DATA;
    if (!ctx->worlds.resize(ctx->pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i)
        ctx->worlds[i] = nullptr;
    for (uint32_t i = 0; i < ctx->pool.size(); ++i) {
        uint64_t id;
        ages_space space;
        uint32_t vehicles, wheels, events;
        GET(id);
        GET(space);
        GET(vehicles);
        GET(wheels);
        GET(events);
        Frame frame;
        if (id != ctx->pool.id_at(i) || !frame_from_space(space, &frame) || vehicles < 1
            || vehicles > AGES_VEHICLE_MAX_VEHICLES || wheels < 1 || wheels > kMaxWheelCapacity || events < 1
            || events > kMaxEventCapacity)
            return AGES_ERR_CORRUPT_DATA;
        World* w = world_new(ctx->host, frame, vehicles, wheels, events);
        if (!w) return AGES_ERR_OUT_OF_MEMORY;
        ctx->worlds[ctx->pool.index_at(i)] = w;
        // Until the vehicles are loaded the world's table has holes, which the
        // destructor and clear_state tolerate (null pointers).
        r = w->pool.load(b);
        if (r != AGES_OK) return r;
        if (w->pool.slot_count() > AGES_VEHICLE_MAX_VEHICLES) return AGES_ERR_CORRUPT_DATA;
        if (!w->vehicles.resize(w->pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t k = 0; k < w->vehicles.size(); ++k)
            w->vehicles[k] = nullptr;
    }
    return AGES_OK;
}

ages_result load_vehicles(ages_plugin_ctx* ctx, BlobReader& b)
{
    for (uint32_t i = 0; i < ctx->pool.size(); ++i) {
        World& w = *ctx->worlds[ctx->pool.index_at(i)];
        for (uint32_t k = 0; k < w.pool.size(); ++k) {
            uint64_t handle, world, user;
            GET(handle);
            GET(world);
            GET(user);
            if (handle != w.pool.id_at(k) || world != ctx->pool.id_at(i)) return AGES_ERR_CORRUPT_DATA;
            ages_vehicle_desc* desc = nullptr;
            ages_result r = desc_read(b, ctx->host, &desc);
            if (r != AGES_OK) return r;
            r = vehicle_new(w, desc, user, &w.vehicles[w.pool.index_at(k)]);
            if (r != AGES_OK) return r == AGES_ERR_OUT_OF_MEMORY ? r : AGES_ERR_CORRUPT_DATA;
        }
    }
    return AGES_OK;
}

ages_result load_dynamic(ages_plugin_ctx* ctx, BlobReader& b)
{
    for (uint32_t i = 0; i < ctx->pool.size(); ++i) {
        World& w = *ctx->worlds[ctx->pool.index_at(i)];
        for (uint32_t k = 0; k < w.pool.size(); ++k) {
            Vehicle& v = *w.vehicles[w.pool.index_at(k)];
            uint64_t handle;
            GET(handle);
            if (handle != w.pool.id_at(k)) return AGES_ERR_CORRUPT_DATA;
            SimDynamic d = {};
            Reader reader{ b };
            if (!visit_dynamic(reader, d) || !reader.finite_floats || d.wheel_count != v.wheel_count)
                return AGES_ERR_CORRUPT_DATA;
            const ages_result r = v.sim.load(d);
            if (r != AGES_OK) return r == AGES_ERR_OUT_OF_MEMORY ? r : AGES_ERR_CORRUPT_DATA;
            GET(v.force);
            if (!force_ok(v.force)) return AGES_ERR_CORRUPT_DATA;
            v.force._pad0 = v.force._pad1 = 0.0f;
            for (uint32_t n = 0; n < v.wheel_count; ++n) {
                ages_vehicle_wheel_state& s = v.wheels[n];
                GET(s);
                if (!wheel_ok(s)) return AGES_ERR_CORRUPT_DATA;
                s.local._pad0 = s.local._pad1 = 0.0f;
                s._pad0 = 0;
            }
            GET(v.telemetry);
            if (!telemetry_ok(v.telemetry) || v.telemetry.wheel_count != v.wheel_count || v.telemetry.user != v.user)
                return AGES_ERR_CORRUPT_DATA;
        }
    }
    return AGES_OK;
}

ages_result load_events(ages_plugin_ctx* ctx, BlobReader& b)
{
    for (uint32_t i = 0; i < ctx->pool.size(); ++i) {
        World& w = *ctx->worlds[ctx->pool.index_at(i)];
        uint32_t count;
        GET(count);
        if (count > w.event_capacity) return AGES_ERR_CORRUPT_DATA;
        bool dropped = false;
        for (uint32_t k = 0; k < count; ++k) {
            ages_vehicle_event e;
            GET(e);
            if (e.kind < AGES_VEHICLE_EVENT_GEAR_CHANGED || e.kind > AGES_VEHICLE_EVENT_WAKE
                || e.wheel >= AGES_VEHICLE_MAX_WHEELS)
                return AGES_ERR_CORRUPT_DATA;
            e._pad0 = 0;
            w.push_event(e, &dropped);
        }
    }
    return AGES_OK;
}

#undef GET

ages_result load_chunks(ages_plugin_ctx* ctx, BlobReader& b)
{
    static const uint32_t kOrder[] = { kChunkWorlds, kChunkVehicles, kChunkDynamic, kChunkEvents };
    uint32_t next = 0;
    ages_state_chunk chunk;
    while (b.next_chunk(&chunk)) {
        if (next < 4 && chunk.tag == kOrder[next]) {
            if (chunk.version != kChunkVersion) return AGES_ERR_CORRUPT_DATA;
            const ages_result r = next == 0   ? load_worlds(ctx, b)
                                  : next == 1 ? load_vehicles(ctx, b)
                                  : next == 2 ? load_dynamic(ctx, b)
                                              : load_events(ctx, b);
            if (r != AGES_OK) return r;
            if (b.remaining() != 0) return AGES_ERR_CORRUPT_DATA;
            ++next;
        } else if ((chunk.flags & AGES_CHUNK_REQUIRED) || chunk.tag == kChunkWorlds || chunk.tag == kChunkVehicles
                   || chunk.tag == kChunkDynamic || chunk.tag == kChunkEvents) {
            return AGES_ERR_CORRUPT_DATA;
        }
    }
    return next >= 3 ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

} // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < ctx->pool.size(); ++i)
        if (ctx->worlds[ctx->pool.index_at(i)]->stepping) return AGES_ERR_STATE;
    BlobWriter b(ctx->host, "vehicle", AGES_VEHICLE_STATE_SCHEMA);
    Writer writer{ b };

    b.begin_chunk(kChunkWorlds, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->pool.save(b);
    for (uint32_t i = 0; i < ctx->pool.size(); ++i) {
        const World& w = *ctx->worlds[ctx->pool.index_at(i)];
        b.put(ctx->pool.id_at(i));
        b.put(w.frame.source);
        b.put(w.vehicle_capacity);
        b.put(w.wheel_capacity);
        b.put(w.event_capacity);
        w.pool.save(b);
    }
    b.end_chunk();

    b.begin_chunk(kChunkVehicles, kChunkVersion, AGES_CHUNK_REQUIRED);
    for_each_vehicle(ctx, [&](uint64_t world, World&, uint64_t handle, Vehicle& v) {
        b.put(handle);
        b.put(world);
        b.put(v.user);
        desc_write(b, *v.desc);
    });
    b.end_chunk();

    b.begin_chunk(kChunkDynamic, kChunkVersion, AGES_CHUNK_REQUIRED);
    for_each_vehicle(ctx, [&](uint64_t, World&, uint64_t handle, Vehicle& v) {
        b.put(handle);
        SimDynamic d = {};
        v.sim.save(&d);
        visit_dynamic(writer, d);
        b.put(v.force);
        for (uint32_t n = 0; n < v.wheel_count; ++n)
            b.put(v.wheels[n]);
        b.put(v.telemetry);
    });
    b.end_chunk();

    b.begin_chunk(kChunkEvents, kChunkVersion);
    for (uint32_t i = 0; i < ctx->pool.size(); ++i) {
        const World& w = *ctx->worlds[ctx->pool.index_at(i)];
        b.put(w.ring_count);
        for (uint32_t k = 0; k < w.ring_count; ++k)
            b.put(w.event_at(k));
    }
    b.end_chunk();
    return b.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->pool.size() != 0) return AGES_ERR_STATE;
    BlobReader b;
    ages_result r = b.open(blob, blob_size, "vehicle");
    if (r != AGES_OK) return r;
    if (b.schema() != AGES_VEHICLE_STATE_SCHEMA) return AGES_ERR_VERSION;
    ctx->clear_state();
    r = load_chunks(ctx, b);
    if (r != AGES_OK) ctx->clear_state(); // leave the context valid and empty
    return r;
}

} // namespace vehicle
} // namespace ages
