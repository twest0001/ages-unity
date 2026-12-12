// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the glue ctests: checks and the host spaces they run in.
#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <vector>

#include "ages/ages_vehicle.h"
#include "ages/core/blob.hpp"
#include "ages/core/dmath.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace glue {

inline int g_failures = 0;

#define CHECK(c)                                                                          \
    do {                                                                                  \
        if (!(c)) {                                                                       \
            if (glue::g_failures < 30) printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #c); \
            ++glue::g_failures;                                                           \
        }                                                                                 \
    } while (0)

// Run one acceptance item and print its verdict.
template <class F>
void section(const char* name, F&& body)
{
    const int before = g_failures;
    body();
    printf("%s %s\n", g_failures == before ? "AGES-PASS" : "AGES-FAIL", name);
    fflush(stdout);
}

inline int result() { return g_failures ? 1 : 0; }

struct Space {
    ages_space value;
    float h; // expected handedness sign
};

inline Space make_space(ages_vec3 up, ages_vec3 forward, ages_vec3 right, int32_t handed, float mpu)
{
    Space s = {};
    s.value.size = sizeof(ages_space);
    s.value.version = AGES_SPACE_VERSION;
    s.value.up = up;
    s.value.forward = forward;
    s.value.right = right;
    s.value.handedness = handed;
    s.value.meters_per_unit = mpu;
    s.h = handed == AGES_HANDED_LEFT ? 1.0f : -1.0f;
    return s;
}

// Z-up left-handed centimetres, the sim's own convention.
inline Space ue_like() { return make_space({ 0, 0, 1 }, { 1, 0, 0 }, { 0, 1, 0 }, AGES_HANDED_LEFT, 0.01f); }
// Y-up, Z-forward, left-handed metres.
inline Space y_up_left() { return make_space({ 0, 1, 0 }, { 0, 0, 1 }, { 1, 0, 0 }, AGES_HANDED_LEFT, 1.0f); }
// Y-up, -Z-forward, right-handed metres.
inline Space y_up_right() { return make_space({ 0, 1, 0 }, { 0, 0, -1 }, { 1, 0, 0 }, AGES_HANDED_RIGHT, 1.0f); }
// Z-up right-handed metres (the CLI host's convention).
inline Space z_up_right() { return make_space({ 0, 0, 1 }, { 1, 0, 0 }, { 0, -1, 0 }, AGES_HANDED_RIGHT, 1.0f); }

// ---- host ---------------------------------------------------------------------

inline std::atomic<long> g_live{ 0 };
inline std::atomic<long> g_warnings{ 0 };
// Allocations left before mem_alloc starts to fail; negative: never fails.
inline std::atomic<long> g_alloc_budget{ -1 };

inline void* AGES_CALL mem_alloc(void*, uint64_t size, uint64_t align, uint32_t)
{
    if (align < sizeof(void*)) align = sizeof(void*);
    if (size > (1ull << 31)) return nullptr;
    if (g_alloc_budget == 0) return nullptr;
    if (g_alloc_budget > 0) --g_alloc_budget;
    unsigned char* raw = static_cast<unsigned char*>(malloc(static_cast<size_t>(size + align + sizeof(void*))));
    if (!raw) return nullptr;
    const uintptr_t p = (reinterpret_cast<uintptr_t>(raw) + sizeof(void*) + align - 1) & ~uintptr_t(align - 1);
    reinterpret_cast<void**>(p)[-1] = raw;
    ++g_live;
    return reinterpret_cast<void*>(p);
}
inline void AGES_CALL mem_free(void*, void* p)
{
    if (!p) return;
    --g_live;
    free(static_cast<void**>(p)[-1]);
}
inline void AGES_CALL log_line(void*, int32_t level, const char*, const char*)
{
    if (level == AGES_LOG_WARN) ++g_warnings;
}

inline const ages_host_api* host()
{
    static const Space space = ue_like();
    static ages_host_api api = [] {
        ages_host_api a = {};
        a.size = sizeof a;
        a.version = AGES_HOST_API_VERSION;
        a.space = &space.value;
        a.mem_alloc = mem_alloc;
        a.mem_free = mem_free;
        a.log = log_line;
        return a;
    }();
    return &api;
}

inline const ages_plugin_desc* plugin() { return ages_plugin_get(AGES_ABI_MAJOR); }
inline const ages_vehicle_api* api() { return static_cast<const ages_vehicle_api*>(plugin()->api); }

typedef std::vector<uint8_t> Bytes;

inline ages_result AGES_CALL write_bytes(void* user, const void* data, uint64_t size)
{
    Bytes* b = static_cast<Bytes*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    b->insert(b->end(), p, p + size);
    return AGES_OK;
}

inline Bytes save_state(ages_plugin_ctx* ctx)
{
    Bytes out;
    const ages_writer w = { &out, write_bytes };
    CHECK(plugin()->state_save(ctx, &w) == AGES_OK);
    return out;
}

// ---- a setup in the host's space ------------------------------------------------

// forward / right / up metres as a host vector in host units.
inline ages_vec3 at(const Space& s, float forward, float right, float up)
{
    namespace dm = ages::dmath;
    const ages_vec3 v = dm::add(dm::add(dm::scale(s.value.forward, forward), dm::scale(s.value.right, right)),
                                dm::scale(s.value.up, up));
    return dm::scale(v, 1.0f / s.value.meters_per_unit);
}

struct Setup {
    ages_vehicle_curve_point slip[3] = { { 0.0f, 0.0f }, { 8.0f, 4000.0f }, { 40.0f, 3000.0f } };
    ages_vehicle_curve_point torque[3] = { { 0.0f, 0.5f }, { 2500.0f, 1.0f }, { 4500.0f, 0.7f } };
    ages_vehicle_curve_point steer[4] = { { 0.0f, 1.0f }, { 8.94f, 0.8f }, { 26.82f, 0.4f }, { 53.64f, 0.3f } };
    ages_vehicle_curve_point custom[2] = { { 0.0f, 0.0f }, { 1.0f, 1.0f } };
    ages_vehicle_wheel_desc wheels[AGES_VEHICLE_MAX_WHEELS] = {};
    ages_vehicle_engine_desc engine = {};
    ages_vehicle_transmission_desc transmission = {};
    ages_vehicle_steering_desc steering = {};
    ages_vehicle_aerofoil_desc aerofoils[1] = {};
    ages_vehicle_thruster_desc thrusters[1] = {};
    ages_vehicle_arcade_desc arcade = {};
    ages_vehicle_input_desc input = {};
    ages_vehicle_desc desc = {};

    // A sedan: 4 wheels, rear driven, in `s`'s axes and units.
    explicit Setup(const Space& s, uint32_t wheel_count = 4)
    {
        const float unit = 1.0f / s.value.meters_per_unit;
        for (uint32_t i = 0; i < wheel_count; ++i) {
            ages_vehicle_wheel_desc& w = wheels[i];
            const bool front = i < 2;
            w.position = at(s, front ? 1.4f : -1.4f - 0.9f * float(i / 4), (i & 1) ? 0.8f : -0.8f, 0.0f);
            w.radius = 0.32f * unit;
            w.width = 0.2f * unit;
            w.mass = 20.0f;
            w.suspension_max_raise = w.suspension_max_drop = 0.1f * unit;
            w.spring_rate = 25000.0f;
            w.spring_preload = 50.0f;
            w.damping_ratio = 0.5f;
            w.wheel_load_ratio = 0.5f;
            w.rollbar_scaling = 0.15f;
            w.suspension_smoothing = 4;
            w.cornering_stiffness = 100000.0f;
            w.friction_multiplier = 2.0f;
            w.side_slip_modifier = 1.0f;
            w.slip_threshold = w.skid_threshold = 0.2f;
            w.max_steer_angle = front ? 40.0f : 0.0f;
            w.max_brake_torque = 1500.0f;
            w.max_handbrake_torque = 3000.0f;
            w.max_wheelspin_rotation = 30.0f;
            w.flags = AGES_VEHICLE_WHEEL_BRAKE
                      | (front ? AGES_VEHICLE_WHEEL_STEERING
                               : AGES_VEHICLE_WHEEL_ENGINE | AGES_VEHICLE_WHEEL_HANDBRAKE);
            w.axle = front ? AGES_VEHICLE_AXLE_FRONT : AGES_VEHICLE_AXLE_REAR;
            w.external_torque_combine = AGES_VEHICLE_TORQUE_COMBINE_ADDITIVE;
            if (i == 1) w.lateral_slip_graph = { slip, 3, 0 };
        }
        engine = { 300.0f, 4500.0f, 1200.0f, 0.05f, 5.0f, 600.0f, { torque, 3, 0 } };
        transmission.type = AGES_VEHICLE_TRANSMISSION_AUTOMATIC;
        transmission.flags = AGES_VEHICLE_TRANSMISSION_AUTO_REVERSE;
        transmission.forward_gear_count = 4;
        transmission.reverse_gear_count = 1;
        const float ratios[4] = { 2.85f, 2.02f, 1.35f, 1.0f };
        memcpy(transmission.forward_ratios, ratios, sizeof ratios);
        transmission.reverse_ratios[0] = 2.86f;
        transmission.final_drive_ratio = 3.08f;
        transmission.change_up_rpm = 4000.0f;
        transmission.change_down_rpm = 2000.0f;
        transmission.gear_change_time = 0.4f;
        transmission.efficiency = 0.9f;
        steering = { AGES_VEHICLE_STEER_ANGLE_RATIO, 0.7f, { steer, 4, 0 } };
        aerofoils[0].offset = at(s, -1.8f, 0.0f, 0.5f);
        aerofoils[0].area = 0.5f;
        aerofoils[0].up_axis = s.value.up;
        aerofoils[0].camber = 3.0f;
        aerofoils[0].stall_angle = 16.0f;
        aerofoils[0].lift_multiplier = aerofoils[0].drag_multiplier = 1.0f;
        thrusters[0].offset = at(s, -2.0f, 0.0f, 0.2f);
        thrusters[0].axis = s.value.forward;
        ages_vehicle_input_rate* rates[7] = { &input.throttle, &input.brake, &input.steering, &input.handbrake,
                                              &input.pitch, &input.roll, &input.yaw };
        for (ages_vehicle_input_rate* r : rates) {
            r->rise_rate = 6.0f;
            r->fall_rate = 10.0f;
        }
        input.steering.function = AGES_VEHICLE_RESPONSE_SQUARED;
        input.yaw.function = AGES_VEHICLE_RESPONSE_CUSTOM;
        input.yaw.custom = { custom, 2, 0 };
        input.stop_threshold = 0.1f;
        input.wrong_direction_threshold = 1.0f;
        input.flags = AGES_VEHICLE_DRIVE_REVERSE_AS_BRAKE;
        desc.size = sizeof desc;
        desc.version = AGES_VEHICLE_DESC_VERSION;
        desc.wheel_count = wheel_count;
        desc.aerofoil_count = 1;
        desc.thruster_count = 1;
        desc.differential = AGES_VEHICLE_DIFF_RWD;
        desc.front_rear_split = 0.5f;
        desc.drag_coefficient = 0.3f;
        desc.downforce_coefficient = 0.3f;
        desc.drag_area = 2.5f;
        desc.sleep_threshold = 0.1f;
        desc.sleep_slope_limit = 0.866f;
        wire();
    }
    Setup(const Setup&) = delete;
    Setup& operator=(const Setup&) = delete;
    void wire()
    {
        desc.wheels = wheels;
        desc.engine = &engine;
        desc.transmission = &transmission;
        desc.steering = &steering;
        desc.aerofoils = aerofoils;
        desc.thrusters = thrusters;
        desc.arcade = &arcade;
        desc.input = &input;
    }
};

// ---- a context, a world and a step driver --------------------------------------

inline ages_vehicle_world_desc world_desc(const Space& s, uint32_t events = 0)
{
    ages_vehicle_world_desc d = {};
    d.size = sizeof d;
    d.version = AGES_VEHICLE_WORLD_DESC_VERSION;
    d.space = s.value;
    d.event_capacity = events;
    return d;
}

struct Context {
    ages_plugin_ctx* ctx = nullptr;
    Context() { CHECK(plugin()->init(host(), &ctx) == AGES_OK); }
    ~Context() { plugin()->shutdown(ctx); }
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;
};

// A flat ground plane at height 0 (along the host's up), bodies held at a fixed
// height. How the range calls are split is the caller's choice.
struct Rig {
    Space space;
    ages_plugin_ctx* ctx;
    ages_vehicle_world world = {};
    std::vector<ages_vehicle_handle> handles;
    std::vector<ages_vehicle_input> inputs;
    std::vector<ages_vehicle_body> bodies;
    std::vector<uint32_t> first;
    std::vector<ages_vehicle_wheel_query> queries;
    std::vector<ages_vehicle_wheel_hit> hits;
    std::vector<ages_vehicle_body_force> forces;
    std::vector<ages_vehicle_wheel_state> wheels;
    uint32_t wheel_total = 0;

    Rig(ages_plugin_ctx* c, const Space& s, uint32_t events = 0) : space(s), ctx(c)
    {
        const ages_vehicle_world_desc d = world_desc(s, events);
        CHECK(api()->world_create(ctx, &d, &world) == AGES_OK);
    }

    // `tune` may change the sedan setup before the vehicle is made.
    ages_vehicle_handle add(uint32_t wheel_count = 4, uint64_t user = 0, void (*tune)(Setup&) = nullptr)
    {
        Setup setup(space, wheel_count);
        if (tune) tune(setup);
        ages_vehicle_handle h = {};
        CHECK(api()->vehicle_create(ctx, world, &setup.desc, user, &h) == AGES_OK);
        handles.push_back(h);
        inputs.push_back(ages_vehicle_input{});
        ages_vehicle_body b = {};
        b.transform.rot = { 0, 0, 0, 1 };
        b.transform.scale = { 1, 1, 1 };
        b.transform.pos = at(space, 0.0f, 3.0f * float(handles.size()), 0.4f);
        b.center_of_mass = b.transform.pos;
        b.mass = 1500.0f;
        bodies.push_back(b);
        return h;
    }

    ages_vehicle_step_desc step_desc() const
    {
        ages_vehicle_step_desc d = {};
        d.size = sizeof d;
        d.version = AGES_VEHICLE_STEP_DESC_VERSION;
        d.dt = 1.0f / 60.0f;
        d.count = static_cast<uint32_t>(handles.size());
        d.gravity = at(space, 0.0f, 0.0f, -9.8f);
        d.vehicles = handles.data();
        d.inputs = inputs.data();
        d.bodies = bodies.data();
        return d;
    }

    ages_result begin()
    {
        first.assign(handles.size(), 0);
        const ages_vehicle_step_desc d = step_desc();
        const ages_result r = api()->step_begin(ctx, world, &d, first.data(), &wheel_total);
        if (r != AGES_OK) return r;
        queries.assign(wheel_total, ages_vehicle_wheel_query{});
        hits.assign(wheel_total, ages_vehicle_wheel_hit{});
        forces.assign(handles.size(), ages_vehicle_body_force{});
        wheels.assign(wheel_total, ages_vehicle_wheel_state{});
        return r;
    }

    ages_view query_view() { return { queries.data(), queries.size(), sizeof(queries[0]), 0 }; }
    ages_cview hit_view() const { return { hits.data(), hits.size(), sizeof(hits[0]), 0 }; }
    ages_view force_view() { return { forces.data(), forces.size(), sizeof(forces[0]), 0 }; }
    ages_view wheel_view() { return { wheels.data(), wheels.size(), sizeof(wheels[0]), 0 }; }

    ages_result query(uint32_t b, uint32_t e)
    {
        const ages_view v = query_view();
        return api()->wheel_queries_range(ctx, world, b, e, &v);
    }
    void trace(uint32_t b, uint32_t e)
    {
        namespace dm = ages::dmath;
        for (uint32_t w = b; w < e; ++w) {
            const ages_vehicle_wheel_query& q = queries[w];
            const float down = -dm::dot(q.direction, space.value.up);
            if (q.distance <= 0.0f || down <= 0.0f) continue;
            const float t = dm::dot(q.origin, space.value.up) / down;
            if (t < 0.0f || t > q.distance) continue;
            ages_vehicle_wheel_hit& h = hits[w];
            h.distance = t;
            h.position = dm::add(q.origin, dm::scale(q.direction, t));
            h.normal = space.value.up;
            h.friction = 0.7f;
            h.flags = AGES_VEHICLE_HIT;
            h.surface = 7 + w % 3;
        }
    }
    ages_result simulate(uint32_t b, uint32_t e)
    {
        const ages_cview h = hit_view();
        const ages_view f = force_view(), w = wheel_view();
        return api()->simulate_range(ctx, world, b, e, &h, &f, &w);
    }
    ages_result end() { return api()->step_end(ctx, world); }
    void step()
    {
        CHECK(begin() == AGES_OK);
        const uint32_t n = static_cast<uint32_t>(handles.size());
        CHECK(query(0, n) == AGES_OK);
        trace(0, wheel_total);
        CHECK(simulate(0, n) == AGES_OK);
        CHECK(end() == AGES_OK);
    }
};

} // namespace glue
