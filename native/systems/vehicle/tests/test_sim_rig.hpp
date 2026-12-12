// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// test_sim_rig.hpp - the default test sedan (1500 kg, four wheels at
// (+-135, +-80, -20) cm) and a driver that steps VehicleSim against the test
// body. Shared by the test_sim_*.cpp files.
#ifndef AGES_VEHICLE_TEST_SIM_RIG_HPP
#define AGES_VEHICLE_TEST_SIM_RIG_HPP

#include <cstdio>
#include <cstring>

#include "sim_test_body.hpp"

namespace sim_test {

using ages::vehicle::sim_desc_defaults;
using ages::vehicle::SimDynamic;
using ages::vehicle::SimInput;
using ages::vehicle::SimTelemetry;
using ages::vehicle::SimWheelOut;
using ages::vehicle::VehicleSim;

constexpr float kDt = 1.0f / 60.0f;

inline int& failures()
{
    static int count = 0;
    return count;
}

inline bool check(bool ok, const char* name, double a = 0.0, double b = 0.0)
{
    std::printf("%s %s (%.6g, %.6g)\n", ok ? "AGES-PASS" : "AGES-FAIL", name, a, b);
    if (!ok) ++failures();
    return ok;
}

// The desc points into this object, so fill() it in place and do not copy it.
struct Sedan {
    ages_vehicle_curve_point torque[4];
    ages_vehicle_wheel_desc wheels[4];
    ages_vehicle_engine_desc engine;
    ages_vehicle_transmission_desc transmission;
    ages_vehicle_desc desc;

    bool fill()
    {
        bool ok = sim_desc_defaults(AGES_VEHICLE_DEFAULTS_VEHICLE, &desc, sizeof(desc)) == AGES_OK;
        ok &= sim_desc_defaults(AGES_VEHICLE_DEFAULTS_ENGINE, &engine, sizeof(engine)) == AGES_OK;
        ok &= sim_desc_defaults(AGES_VEHICLE_DEFAULTS_TRANSMISSION, &transmission, sizeof(transmission)) == AGES_OK;
        torque[0] = {0.0f, 0.5f};
        torque[1] = {1200.0f, 0.7f};
        torque[2] = {3000.0f, 1.0f};
        torque[3] = {4500.0f, 0.8f};
        engine.torque_curve.points = torque;
        engine.torque_curve.count = 4;

        for (int i = 0; i < 4; ++i) {
            ok &= sim_desc_defaults(AGES_VEHICLE_DEFAULTS_WHEEL, &wheels[i], sizeof(wheels[i])) == AGES_OK;
            const bool front = i < 2;
            ages_vehicle_wheel_desc& w = wheels[i];
            // The sim takes geometry in cm.
            w.position = {front ? 135.0f : -135.0f, (i & 1) ? 80.0f : -80.0f, -20.0f};
            w.radius = 32.0f;
            w.width = 20.0f;
            w.suspension_max_raise = 10.0f;
            w.suspension_max_drop = 10.0f;
            w.axle = front ? AGES_VEHICLE_AXLE_FRONT : AGES_VEHICLE_AXLE_REAR;
            w.flags = AGES_VEHICLE_WHEEL_BRAKE
                | (front ? AGES_VEHICLE_WHEEL_STEERING : AGES_VEHICLE_WHEEL_HANDBRAKE);
        }
        desc.wheels = wheels;
        desc.wheel_count = 4;
        desc.engine = &engine;
        desc.transmission = &transmission;
        return ok;
    }
};

struct Rig {
    Sedan sedan;
    VehicleSim sim;
    Body body;
    World world;
    SimForces forces = {};
    SimWheelOut out[AGES_VEHICLE_MAX_WHEELS] = {};

    bool configure()
    {
        body.pos = {0.0f, 0.0f, 55.0f};
        return sim.configure(sedan.desc, false) == AGES_OK;
    }
    bool init() { return sedan.fill() && configure(); }

    void step(const SimInput& input)
    {
        SimQuery queries[AGES_VEHICLE_MAX_WHEELS] = {};
        SimHit hits[AGES_VEHICLE_MAX_WHEELS] = {};
        sim.begin(kDt, {0.0f, 0.0f, -kGravity}, body.sim_body(), input);
        sim.queries(queries);
        for (uint32_t i = 0; i < sim.wheel_count(); ++i) hits[i] = world.trace(queries[i]);
        sim.simulate(hits, &forces, out);
        body.integrate(forces, kDt);
    }

    void run(const SimInput& input, float seconds)
    {
        const int steps = static_cast<int>(seconds / kDt + 0.5f);
        for (int i = 0; i < steps; ++i) step(input);
    }

    SimTelemetry telemetry() const
    {
        SimTelemetry t = {};
        sim.telemetry(&t);
        return t;
    }
};

inline SimInput pedals(float throttle, float brake = 0.0f, float steering = 0.0f)
{
    SimInput in = {};
    in.throttle = throttle;
    in.brake = brake;
    in.steering = steering;
    return in;
}

} // namespace sim_test

#endif // AGES_VEHICLE_TEST_SIM_RIG_HPP
