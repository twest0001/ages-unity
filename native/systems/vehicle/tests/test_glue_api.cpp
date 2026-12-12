// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The API surface of the glue: invalid input changes nothing, stale handles,
// limits and call-order rules.

#include <math.h>

#include <functional>

#include "test_glue_util.hpp"

using namespace glue;

namespace {

struct Case {
    const char* name;
    std::function<void(Setup&)> damage;
};

const std::vector<Case>& setup_cases()
{
    static const std::vector<Case> cases = {
        { "size", [](Setup& s) { s.desc.size = 8; } },
        { "version", [](Setup& s) { s.desc.version = 2; } },
        { "wheel count", [](Setup& s) { s.desc.wheel_count = AGES_VEHICLE_MAX_WHEELS + 1; } },
        { "aerofoil count", [](Setup& s) { s.desc.aerofoil_count = 1000; } },
        { "thruster count", [](Setup& s) { s.desc.thruster_count = 0xFFFFFFFFu; } },
        { "null wheels", [](Setup& s) { s.desc.wheels = nullptr; } },
        { "null aerofoils", [](Setup& s) { s.desc.aerofoils = nullptr; } },
        { "null thrusters", [](Setup& s) { s.desc.thrusters = nullptr; } },
        { "differential", [](Setup& s) { s.desc.differential = 4; } },
        { "split", [](Setup& s) { s.desc.front_rear_split = NAN; } },
        { "drag", [](Setup& s) { s.desc.drag_coefficient = INFINITY; } },
        { "drag area", [](Setup& s) { s.desc.drag_area = -1.0f; } },
        { "sleep", [](Setup& s) { s.desc.sleep_slope_limit = NAN; } },
        { "wheel position", [](Setup& s) { s.wheels[2].position.y = NAN; } },
        { "radius zero", [](Setup& s) { s.wheels[0].radius = 0.0f; } },
        { "radius negative", [](Setup& s) { s.wheels[0].radius = -1.0f; } },
        { "wheel mass", [](Setup& s) { s.wheels[3].mass = 0.0f; } },
        { "axis length", [](Setup& s) { s.wheels[1].suspension_axis = { 0.0f, 0.0f, -2.0f }; } },
        { "spring", [](Setup& s) { s.wheels[1].spring_rate = NAN; } },
        { "steer", [](Setup& s) { s.wheels[0].max_steer_angle = INFINITY; } },
        { "smoothing", [](Setup& s) { s.wheels[0].suspension_smoothing = 11; } },
        { "load ratio", [](Setup& s) { s.wheels[0].wheel_load_ratio = 1.5f; } },
        { "axle", [](Setup& s) { s.wheels[0].axle = 3; } },
        { "sweep", [](Setup& s) { s.wheels[0].sweep_shape = 2; } },
        { "combine", [](Setup& s) { s.wheels[0].external_torque_combine = -1; } },
        { "graph count", [](Setup& s) { s.wheels[1].lateral_slip_graph.count = 65; } },
        { "graph null", [](Setup& s) { s.wheels[0].lateral_slip_graph = { nullptr, 2, 0 }; } },
        { "graph order", [](Setup& s) { s.slip[2].x = 1.0f; } },
        { "torque order", [](Setup& s) { s.torque[2].x = -1.0f; } },
        { "torque value", [](Setup& s) { s.torque[1].y = NAN; } },
        { "max rpm", [](Setup& s) { s.engine.max_rpm = 0.0f; } },
        { "moi", [](Setup& s) { s.engine.rev_up_moi = 0.0f; } },
        { "max rpm huge", [](Setup& s) { s.engine.max_rpm = 70000.0f; } },
        { "torque all zero", [](Setup& s) { s.torque[0].y = s.torque[1].y = s.torque[2].y = 0.0f; } },
        { "shift rpm huge", [](Setup& s) { s.transmission.change_up_rpm = 2.0e6f; } },
        { "steer too far", [](Setup& s) { s.wheels[0].max_steer_angle = -181.0f; } },
        { "stall angle", [](Setup& s) { s.aerofoils[0].stall_angle = 0.0f; } },
        { "forward gears none", [](Setup& s) { s.transmission.forward_gear_count = 0; } },
        { "forward gears many", [](Setup& s) { s.transmission.forward_gear_count = 17; } },
        { "reverse gears", [](Setup& s) { s.transmission.reverse_gear_count = 5; } },
        { "gear ratio", [](Setup& s) { s.transmission.forward_ratios[3] = 0.0f; } },
        { "final drive", [](Setup& s) { s.transmission.final_drive_ratio = 0.0f; } },
        { "transmission type", [](Setup& s) { s.transmission.type = 2; } },
        { "steering type", [](Setup& s) { s.steering.type = 3; } },
        { "steering curve", [](Setup& s) { s.steer[1].x = 100.0f; } },
        { "aerofoil axis", [](Setup& s) { s.aerofoils[0].up_axis = { 0.0f, 0.0f, 0.0f }; } },
        { "aerofoil area", [](Setup& s) { s.aerofoils[0].area = -1.0f; } },
        { "thruster axis", [](Setup& s) { s.thrusters[0].axis = { 1.0f, 1.0f, 0.0f }; } },
        { "thruster type", [](Setup& s) { s.thrusters[0].type = 5; } },
        { "arcade", [](Setup& s) { s.arcade.position_hold = NAN; } },
        { "input rate", [](Setup& s) { s.input.brake.rise_rate = NAN; } },
        { "input function", [](Setup& s) { s.input.roll.function = 3; } },
        { "input curve", [](Setup& s) { s.custom[1].x = -2.0f; } },
        { "stop threshold", [](Setup& s) { s.input.stop_threshold = -1.0f; } },
    };
    return cases;
}

void bad_setups()
{
    Context c;
    Rig rig(c.ctx, y_up_left());
    const ages_vehicle_handle h = rig.add();
    rig.step();
    const Bytes before = save_state(c.ctx);
    for (const Case& test : setup_cases()) {
        Setup setup(rig.space);
        test.damage(setup);
        ages_vehicle_handle out = {};
        const ages_result created = api()->vehicle_create(c.ctx, rig.world, &setup.desc, 1, &out);
        const ages_result updated = api()->vehicle_set_desc(c.ctx, rig.world, h, &setup.desc);
        if (created != AGES_ERR_INVALID_ARG || updated != AGES_ERR_INVALID_ARG || save_state(c.ctx) != before) {
            printf("  setup case '%s': create %d, set_desc %d\n", test.name, int(created), int(updated));
            CHECK(false);
        }
    }
    // A setup with no sub-structs and no wheels is valid.
    Setup bare(rig.space, 0);
    bare.desc.engine = nullptr;
    bare.desc.transmission = nullptr;
    bare.desc.steering = nullptr;
    bare.desc.arcade = nullptr;
    bare.desc.input = nullptr;
    ages_vehicle_handle out = {};
    CHECK(api()->vehicle_create(c.ctx, rig.world, &bare.desc, 2, &out) == AGES_OK);
}

void handles_and_limits()
{
    Context c;
    Rig rig(c.ctx, ue_like());
    const ages_vehicle_handle h = rig.add(4, 42);
    ages_vehicle_telemetry t = {};
    t.size = sizeof t;
    t.version = AGES_VEHICLE_TELEMETRY_VERSION;
    CHECK(api()->vehicle_get_telemetry(c.ctx, rig.world, h, &t) == AGES_OK);
    // A vehicle that has not stepped may report neutral or first gear.
    CHECK(t.user == 42 && t.wheel_count == 4 && (t.gear == 0 || t.gear == 1));

    ages_vehicle_wheel_state wheels[4];
    uint32_t n = 0;
    CHECK(api()->vehicle_get_wheels(c.ctx, rig.world, h, wheels, 2, &n) == AGES_ERR_BUFFER_TOO_SMALL && n == 4);
    CHECK(api()->vehicle_get_wheels(c.ctx, rig.world, h, wheels, 4, &n) == AGES_OK && n == 4);
    t.version = 9;
    CHECK(api()->vehicle_get_telemetry(c.ctx, rig.world, h, &t) == AGES_ERR_INVALID_ARG);

    const float torques[4] = { 1, 2, 3, 4 };
    CHECK(api()->vehicle_set_wheel_torques(c.ctx, rig.world, h, torques, nullptr, 3) == AGES_ERR_INVALID_ARG);
    const float nan_torques[4] = { 1, NAN, 3, 4 };
    CHECK(api()->vehicle_set_wheel_torques(c.ctx, rig.world, h, nan_torques, nullptr, 4) == AGES_ERR_INVALID_ARG);
    CHECK(api()->vehicle_set_wheel_torques(c.ctx, rig.world, h, torques, torques, 4) == AGES_OK);

    // Stale vehicle handle, and the slot is reused under a new one.
    CHECK(api()->vehicle_destroy(c.ctx, rig.world, h) == AGES_OK);
    CHECK(api()->vehicle_destroy(c.ctx, rig.world, h) == AGES_ERR_INVALID_HANDLE);
    CHECK(api()->vehicle_reset(c.ctx, rig.world, h) == AGES_ERR_INVALID_HANDLE);
    CHECK(api()->vehicle_get_wheels(c.ctx, rig.world, h, wheels, 4, &n) == AGES_ERR_INVALID_HANDLE);
    const Setup setup(rig.space);
    CHECK(api()->vehicle_set_desc(c.ctx, rig.world, h, &setup.desc) == AGES_ERR_INVALID_HANDLE);
    CHECK(rig.begin() == AGES_ERR_INVALID_HANDLE);
    rig.handles.clear();
    rig.inputs.clear();
    rig.bodies.clear();
    const ages_vehicle_handle again = rig.add();
    CHECK(again.id != h.id);

    // Worlds: the limit, a stale handle, a bad description.
    std::vector<ages_vehicle_world> worlds;
    const ages_vehicle_world_desc d = world_desc(y_up_right());
    ages_vehicle_world w = {};
    for (uint32_t i = 1; i < AGES_VEHICLE_MAX_WORLDS; ++i) {
        CHECK(api()->world_create(c.ctx, &d, &w) == AGES_OK);
        worlds.push_back(w);
    }
    CHECK(api()->world_create(c.ctx, &d, &w) == AGES_ERR_OUT_OF_MEMORY);
    CHECK(api()->world_destroy(c.ctx, worlds[0]) == AGES_OK);
    CHECK(api()->world_destroy(c.ctx, worlds[0]) == AGES_ERR_INVALID_HANDLE);
    CHECK(api()->vehicle_destroy(c.ctx, worlds[0], again) == AGES_ERR_INVALID_HANDLE);
    ages_vehicle_world_desc bad = d;
    bad.space.handedness = AGES_HANDED_LEFT;
    CHECK(api()->world_create(c.ctx, &bad, &w) == AGES_ERR_INVALID_ARG);
    bad = d;
    bad.flags = 1;
    CHECK(api()->world_create(c.ctx, &bad, &w) == AGES_ERR_INVALID_ARG);
    bad = d;
    bad.version = 3;
    CHECK(api()->world_create(c.ctx, &bad, &w) == AGES_ERR_INVALID_ARG);

    int64_t value = 0;
    CHECK(plugin()->query(c.ctx, "max_wheels", &value) == AGES_OK && value == AGES_VEHICLE_MAX_WHEELS);
    CHECK(plugin()->query(c.ctx, "max_worlds", &value) == AGES_OK && value == AGES_VEHICLE_MAX_WORLDS);
    CHECK(plugin()->query(c.ctx, "nonsense", &value) == AGES_ERR_NOT_FOUND);
    ages_vehicle_desc defaults = {};
    CHECK(api()->desc_defaults(c.ctx, AGES_VEHICLE_DEFAULTS_VEHICLE, &defaults, sizeof defaults) == AGES_OK);
    CHECK(api()->desc_defaults(c.ctx, AGES_VEHICLE_DEFAULTS_VEHICLE, &defaults, 4) == AGES_ERR_INVALID_ARG);
}

void step_rules()
{
    Context c;
    Rig rig(c.ctx, y_up_right());
    rig.add();
    rig.add();
    rig.step();
    const Bytes before = save_state(c.ctx);

    auto rejects = [&](const char* name, ages_vehicle_step_desc d, ages_result want) {
        uint32_t total = 0;
        const ages_result r = api()->step_begin(c.ctx, rig.world, &d, nullptr, &total);
        if (r != want || save_state(c.ctx) != before) {
            printf("  step case '%s': %d\n", name, int(r));
            CHECK(false);
        }
    };
    ages_vehicle_step_desc d = rig.step_desc();
    d.dt = 0.0f;
    rejects("dt", d, AGES_ERR_INVALID_ARG);
    d = rig.step_desc();
    d.dt = NAN;
    rejects("dt nan", d, AGES_ERR_INVALID_ARG);
    d = rig.step_desc();
    d.gravity.x = NAN;
    rejects("gravity", d, AGES_ERR_INVALID_ARG);
    d = rig.step_desc();
    d.version = 5;
    rejects("version", d, AGES_ERR_INVALID_ARG);
    d = rig.step_desc();
    d.inputs = nullptr;
    rejects("inputs", d, AGES_ERR_INVALID_ARG);
    const ages_vehicle_handle twice[2] = { rig.handles[0], rig.handles[0] };
    d = rig.step_desc();
    d.vehicles = twice;
    rejects("duplicate", d, AGES_ERR_INVALID_ARG);
    const ages_vehicle_handle stale[2] = { rig.handles[0], { rig.handles[1].id + (1ull << 32) } };
    d = rig.step_desc();
    d.vehicles = stale;
    rejects("stale", d, AGES_ERR_INVALID_HANDLE);
    rig.bodies[1].mass = 0.0f;
    rejects("mass", rig.step_desc(), AGES_ERR_INVALID_ARG);
    rig.bodies[1].mass = 1500.0f;
    rig.bodies[1].transform.rot = { 0, 0, 0, 0 };
    rejects("rotation", rig.step_desc(), AGES_ERR_INVALID_ARG);
    rig.bodies[1].transform.rot = { 0, 0, 0, 1 };
    rig.inputs[0].throttle = NAN;
    rejects("input", rig.step_desc(), AGES_ERR_INVALID_ARG);
    rig.inputs[0].throttle = 0.0f;

    // Order rules.
    CHECK(rig.end() == AGES_ERR_STATE);
    CHECK(rig.query(0, 1) == AGES_ERR_STATE);
    CHECK(rig.begin() == AGES_OK);
    CHECK(rig.wheel_total == 8 && rig.first[0] == 0 && rig.first[1] == 4);
    Bytes out;
    const ages_writer writer = { &out, write_bytes };
    CHECK(plugin()->state_save(c.ctx, &writer) == AGES_ERR_STATE);
    const Setup setup(rig.space);
    ages_vehicle_handle h = {};
    CHECK(api()->vehicle_create(c.ctx, rig.world, &setup.desc, 0, &h) == AGES_ERR_STATE);
    CHECK(api()->vehicle_destroy(c.ctx, rig.world, rig.handles[0]) == AGES_ERR_STATE);
    CHECK(api()->vehicle_set_desc(c.ctx, rig.world, rig.handles[0], &setup.desc) == AGES_ERR_STATE);
    CHECK(api()->vehicle_reset(c.ctx, rig.world, rig.handles[0]) == AGES_ERR_STATE);
    CHECK(rig.simulate(0, 2) == AGES_ERR_STATE); // no queries yet
    CHECK(rig.query(1, 0) == AGES_ERR_INVALID_ARG);
    CHECK(rig.query(0, 3) == AGES_ERR_INVALID_ARG);
    ages_view small = rig.query_view();
    small.count = 7;
    CHECK(api()->wheel_queries_range(c.ctx, rig.world, 0, 2, &small) == AGES_ERR_INVALID_ARG);
    small = rig.query_view();
    small.stride = 8;
    CHECK(api()->wheel_queries_range(c.ctx, rig.world, 0, 2, &small) == AGES_ERR_INVALID_ARG);
    CHECK(rig.query(0, 2) == AGES_OK);
    rig.trace(0, rig.wheel_total);
    CHECK(rig.simulate(0, 1) == AGES_OK);
    CHECK(rig.end() == AGES_ERR_STATE); // slot 1 not simulated
    CHECK(rig.simulate(0, 1) == AGES_ERR_STATE); // twice
    CHECK(rig.query(0, 1) == AGES_ERR_STATE);
    const ages_cview h8 = rig.hit_view();
    ages_view forces = rig.force_view();
    forces.count = 1;
    CHECK(api()->simulate_range(c.ctx, rig.world, 1, 2, &h8, &forces, nullptr) == AGES_ERR_INVALID_ARG);
    forces = rig.force_view();
    CHECK(api()->simulate_range(c.ctx, rig.world, 1, 2, &h8, &forces, nullptr) == AGES_OK);
    CHECK(rig.end() == AGES_OK);
    CHECK(rig.end() == AGES_ERR_STATE);

    // An abandoned step is replaced, with a warning.
    const long warnings = g_warnings;
    CHECK(rig.begin() == AGES_OK);
    rig.step();
    CHECK(g_warnings == warnings + 1);

    // An empty step.
    d = rig.step_desc();
    d.count = 0;
    d.vehicles = nullptr;
    d.inputs = nullptr;
    d.bodies = nullptr;
    uint32_t total = 99;
    CHECK(api()->step_begin(c.ctx, rig.world, &d, nullptr, &total) == AGES_OK && total == 0);
    CHECK(rig.end() == AGES_OK);
}

} // namespace

int main()
{
    section("vehicle glue api: bad setups change nothing", bad_setups);
    section("vehicle glue api: handles and limits", handles_and_limits);
    section("vehicle glue api: step rules", step_rules);
    section("vehicle glue api: nothing leaks", [] { CHECK(g_live == 0); });
    return result();
}
