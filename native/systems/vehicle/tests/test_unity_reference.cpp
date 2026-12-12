// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// test_unity_reference.cpp - native regression references for the host-side checks
// accelerate, brake and corner. It builds the host sedan (VehicleRigs.Sedan, in
// the host's space and metres), converts it as the library does, and runs the drive
// scripts of VehicleValidators at 60 Hz on the test body. The pinned numbers are
// the ones in VehicleValidators.Reference.

#include <cmath>

#include "src/frame.hpp"
#include "test_sim_rig.hpp"

using namespace sim_test;
using ages::vehicle::Frame;

namespace {

constexpr float kGravityHost = 981.0f; // cm/s^2
constexpr float kAngularDamping = 0.05f;

// The host assets bake each curve at 32 even steps; their keys are joined by
// straight lines.
template <int N>
void sample(const ages_vehicle_curve_point (&keys)[N], ages_vehicle_curve_point* out)
{
    for (int i = 0; i < 32; ++i) {
        const float x = keys[0].x + (keys[N - 1].x - keys[0].x) * (static_cast<float>(i) / 31.0f);
        int k = 0;
        while (k + 2 < N && x > keys[k + 1].x) ++k;
        const float t = (x - keys[k].x) / (keys[k + 1].x - keys[k].x);
        out[i] = {x, keys[k].y + (keys[k + 1].y - keys[k].y) * t};
    }
}

// SteeringSetupAsset's default speed curve (a Hermite AnimationCurve), baked the same way.
struct Key {
    float x, y, in, out;
};

void sample_steering(ages_vehicle_curve_point* out)
{
    const Key keys[4] = {{0.0f, 1.0f, 0.0f, -0.022371f},
                         {8.94f, 0.8f, -0.022371f, -0.022371f},
                         {26.82f, 0.4f, -0.022371f, -0.003729f},
                         {53.64f, 0.3f, -0.003729f, 0.0f}};
    for (int i = 0; i < 32; ++i) {
        const float x = keys[3].x * (static_cast<float>(i) / 31.0f);
        int k = 0;
        while (k + 2 < 4 && x > keys[k + 1].x) ++k;
        const float h = keys[k + 1].x - keys[k].x;
        const float t = (x - keys[k].x) / h;
        const float t2 = t * t, t3 = t2 * t;
        out[i] = {x, (2 * t3 - 3 * t2 + 1) * keys[k].y + (t3 - 2 * t2 + t) * h * keys[k].out
                         + (-2 * t3 + 3 * t2) * keys[k + 1].y + (t3 - t2) * h * keys[k + 1].in};
    }
}

struct HostSedan {
    ages_vehicle_curve_point torque[32];
    ages_vehicle_curve_point steer_speed[32];
    ages_vehicle_wheel_desc wheels[4];
    ages_vehicle_engine_desc engine;
    ages_vehicle_transmission_desc transmission;
    ages_vehicle_steering_desc steering;
    ages_vehicle_desc desc;

    bool fill()
    {
        bool ok = sim_desc_defaults(AGES_VEHICLE_DEFAULTS_VEHICLE, &desc, sizeof(desc)) == AGES_OK;
        ok &= sim_desc_defaults(AGES_VEHICLE_DEFAULTS_ENGINE, &engine, sizeof(engine)) == AGES_OK;
        ok &= sim_desc_defaults(AGES_VEHICLE_DEFAULTS_TRANSMISSION, &transmission, sizeof(transmission)) == AGES_OK;
        ok &= sim_desc_defaults(AGES_VEHICLE_DEFAULTS_STEERING, &steering, sizeof(steering)) == AGES_OK;

        engine.max_torque = 320.0f;
        engine.max_rpm = 6000.0f;
        engine.idle_rpm = 900.0f;
        engine.brake_effect = 0.05f;
        engine.rev_up_moi = 5.0f;
        engine.rev_down_rate = 600.0f;
        const ages_vehicle_curve_point keys[5] = {{0, 200}, {1000, 260}, {2500, 320}, {4500, 310}, {6000, 250}};
        sample(keys, torque);
        engine.torque_curve.points = torque;
        engine.torque_curve.count = 32;

        const float forward[5] = {3.5f, 2.1f, 1.4f, 1.05f, 0.8f};
        transmission.type = AGES_VEHICLE_TRANSMISSION_AUTOMATIC;
        transmission.flags = AGES_VEHICLE_TRANSMISSION_AUTO_REVERSE;
        transmission.forward_gear_count = 5;
        for (int i = 0; i < 5; ++i) transmission.forward_ratios[i] = forward[i];
        transmission.reverse_gear_count = 1;
        transmission.reverse_ratios[0] = 3.4f;
        transmission.final_drive_ratio = 3.5f;
        transmission.change_up_rpm = 5200.0f;
        transmission.change_down_rpm = 2200.0f;
        transmission.gear_change_time = 0.3f;
        transmission.efficiency = 0.9f;

        sample_steering(steer_speed);
        steering.speed_curve.points = steer_speed;
        steering.speed_curve.count = 32;
        steering.type = AGES_VEHICLE_STEER_ACKERMANN;
        steering.angle_ratio = 0.7f;

        for (int i = 0; i < 4; ++i) {
            ages_vehicle_wheel_desc& w = wheels[i];
            ok &= sim_desc_defaults(AGES_VEHICLE_DEFAULTS_WHEEL, &w, sizeof(w)) == AGES_OK;
            const bool front = i < 2;
            w.position = {(i & 1) ? 0.81f : -0.81f, 0.0f, front ? 1.35f : -1.35f};
            w.radius = 0.33f;
            w.width = front ? 0.22f : 0.24f;
            w.mass = 20.0f;
            w.suspension_max_raise = 0.1f;
            w.suspension_max_drop = 0.12f;
            w.spring_rate = front ? 37000.0f : 35000.0f;
            w.spring_preload = 50.0f;
            w.damping_ratio = 0.5f;
            w.wheel_load_ratio = 0.5f;
            w.rollbar_scaling = 0.15f;
            w.cornering_stiffness = 100000.0f;
            w.friction_multiplier = 2.0f;
            w.side_slip_modifier = 1.0f;
            w.slip_threshold = 0.2f;
            w.skid_threshold = 0.2f;
            w.max_steer_angle = front ? 36.0f : 50.0f;
            w.max_brake_torque = front ? 2200.0f : 1600.0f;
            w.max_handbrake_torque = 3000.0f;
            w.max_wheelspin_rotation = 30.0f;
            w.axle = front ? AGES_VEHICLE_AXLE_FRONT : AGES_VEHICLE_AXLE_REAR;
            w.flags = front ? (AGES_VEHICLE_WHEEL_STEERING | AGES_VEHICLE_WHEEL_BRAKE | AGES_VEHICLE_WHEEL_ABS)
                            : (AGES_VEHICLE_WHEEL_BRAKE | AGES_VEHICLE_WHEEL_HANDBRAKE | AGES_VEHICLE_WHEEL_ENGINE
                               | AGES_VEHICLE_WHEEL_ABS | AGES_VEHICLE_WHEEL_TRACTION_CONTROL);
        }

        desc.flags = 0;
        desc.differential = AGES_VEHICLE_DIFF_RWD;
        desc.front_rear_split = 0.5f;
        desc.drag_coefficient = 0.3f;
        desc.downforce_coefficient = 0.3f;
        desc.drag_area = 2.2f;
        desc.sleep_threshold = 0.1f;
        desc.sleep_slope_limit = 0.866f;
        desc.wheels = wheels;
        desc.wheel_count = 4;
        desc.engine = &engine;
        desc.transmission = &transmission;
        desc.steering = &steering;
        return ok;
    }
};

struct Car {
    VehicleSim sim;
    Body body;
    World world;
    SimForces forces = {};
    SimWheelOut out[AGES_VEHICLE_MAX_WHEELS] = {};

    bool init()
    {
        static HostSedan sedan;
        static ages_vehicle_desc local;
        static ages_vehicle_wheel_desc wheels[AGES_VEHICLE_MAX_WHEELS];
        static ages_vehicle_aerofoil_desc aerofoils[AGES_VEHICLE_MAX_AEROFOILS];
        static ages_vehicle_thruster_desc thrusters[AGES_VEHICLE_MAX_THRUSTERS];

        ages_space space = {};
        space.size = sizeof(space);
        space.version = AGES_SPACE_VERSION;
        space.up = {0.0f, 1.0f, 0.0f};
        space.forward = {0.0f, 0.0f, 1.0f};
        space.right = {1.0f, 0.0f, 0.0f};
        space.handedness = AGES_HANDED_LEFT;
        space.meters_per_unit = 1.0f;

        Frame frame;
        if (!sedan.fill() || !ages::vehicle::frame_from_space(space, &frame)) return false;
        ages::vehicle::frame_desc_to_sim(frame, sedan.desc, &local, wheels, aerofoils, thrusters);

        // The body box of the rig (1.72 x 0.46 x 4.3 m) and its centre of mass.
        body.half_extents = {215.0f, 86.0f, 23.0f};
        body.com_local = {5.0f, 0.0f, 12.0f};
        body.pos = {0.0f, 0.0f, 55.0f};
        world.friction = 0.7f;
        return sim.configure(local, false) == AGES_OK;
    }

    void step(const SimInput& input)
    {
        SimQuery queries[AGES_VEHICLE_MAX_WHEELS] = {};
        SimHit hits[AGES_VEHICLE_MAX_WHEELS] = {};
        sim.begin(kDt, {0.0f, 0.0f, -kGravityHost}, body.sim_body(), input);
        sim.queries(queries);
        for (uint32_t i = 0; i < sim.wheel_count(); ++i) hits[i] = world.trace(queries[i]);
        sim.simulate(hits, &forces, out);
        body.integrate(forces, kDt);
        if (!body.sleeping) {
            // The test body's gravity is 980; the host's is 981 and it damps spin.
            body.velocity.z -= (kGravityHost - kGravity) * kDt;
            body.omega = dm::scale(body.omega, 1.0f - kAngularDamping * kDt);
        }
    }

    // m/s
    float forward_speed() const { return body.forward_speed() * 0.01f; }

    // Throttle on until the speed; the time it took, or -1.
    float full_throttle_to(float kmh)
    {
        for (int i = 0; i < 40 * 60; ++i) {
            step(pedals(1.0f));
            if (forward_speed() * 3.6f >= kmh) return (i + 1) * kDt;
        }
        return -1.0f;
    }

    void settle()
    {
        for (int i = 0; i < 60; ++i) step(pedals(0.0f));
    }
};

float accelerate()
{
    static Car car;
    if (!car.init()) return -1.0f;
    car.settle();
    return car.full_throttle_to(100.0f);
}

float brake()
{
    static Car car;
    if (!car.init()) return -1.0f;
    car.settle();
    if (car.full_throttle_to(100.0f) < 0.0f) return -1.0f;
    const SimVec3 from = car.body.pos;
    for (int i = 0; i < 20 * 60; ++i) {
        car.step(pedals(0.0f, 1.0f));
        if (car.forward_speed() < 0.5f) return dm::length(dm::sub(car.body.pos, from)) * 0.01f;
    }
    return -1.0f;
}

float corner()
{
    static Car car;
    if (!car.init()) return -1.0f;
    car.settle();
    auto hold = [] {
        const float t = (10.0f - car.forward_speed()) * 0.5f;
        car.step(pedals(t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t), 0.0f, 0.5f));
    };
    int steps = 0;
    do {
        if (++steps > 20 * 60) return -1.0f;
        hold();
    } while (car.forward_speed() <= 9.5f);
    for (int i = 0; i < 480; ++i) hold();
    const float yaw = std::fabs(car.body.omega.z);
    return yaw > 0.02f ? car.body.speed() * 0.01f / yaw : -1.0f;
}

void against(const char* name, float measured, float reference)
{
    check(std::fabs(measured - reference) <= 0.01f * reference, name, measured, reference);
}

} // namespace

int main()
{
    against("0-100 km/h (s)", accelerate(), 6.60f);
    against("100-0 km/h (m)", brake(), 30.66f);
    against("corner radius (m)", corner(), 27.32f);
    return failures() ? 1 : 0;
}
