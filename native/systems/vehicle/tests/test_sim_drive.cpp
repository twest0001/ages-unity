// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// test_sim_drive.cpp - VehicleSim on the test body: setup values, rest and
// sleep, 0-100 and 100-0 km/h, gear changes, a steady corner, reverse and
// airborne.

#include <cmath>

#include "test_sim_rig.hpp"
#include "epic/sim/setup.hpp"

using namespace sim_test;

namespace {

constexpr float kHundredKmh = 2777.78f; // cm/s

void setup_values()
{
    static Sedan sedan;
    static ages::vehicle::VehicleSetup setup;
    if (!check(sedan.fill() && ages::vehicle::ValidateDesc(sedan.desc) == AGES_OK, "setup desc valid")) return;
    ages::vehicle::FillVehicleSetup(sedan.desc, setup);
    check(setup.wheel_count == 4, "setup wheel count", setup.wheel_count, 4);
    check(setup.engine.MaxTorque == 300.0f && setup.engine.MaxRPM == 4500, "setup engine", setup.engine.MaxTorque,
          setup.engine.MaxRPM);
    check(setup.transmission.ForwardRatios.Num() == 4 && setup.transmission.FinalDriveRatio == 3.08f,
          "setup gearbox", setup.transmission.ForwardRatios.Num(), setup.transmission.FinalDriveRatio);
    // UE authoring 1000, times 10000 inside.
    check(setup.wheels[0].CorneringStiffness == 1.0e7f, "setup cornering stiffness",
          setup.wheels[0].CorneringStiffness, 1.0e7);
    check(std::fabs(setup.wheels[0].SlipThreshold - 20.0f) < 1e-3f, "setup slip threshold",
          setup.wheels[0].SlipThreshold, 20.0);
    check(std::fabs(setup.SleepThreshold - 10.0f) < 1e-3f, "setup sleep threshold", setup.SleepThreshold, 10.0);
}

void rest_and_sleep()
{
    static Rig awake;
    if (!check(awake.sedan.fill(), "rest desc")) return;
    awake.sedan.desc.flags |= AGES_VEHICLE_DISABLE_SLEEP;
    if (!check(awake.configure(), "rest configure")) return;
    awake.run(pedals(0.0f), 5.0f);
    const float quarter = 1500.0f * kGravity / 4.0f;
    for (int i = 0; i < 4; ++i) {
        check(std::fabs(awake.out[i].spring_force - quarter) < 0.01f * quarter, "rest spring force",
              awake.out[i].spring_force, quarter);
    }
    check(awake.body.speed() < 0.1f, "rest speed at 5 s", awake.body.speed(), 0.1);

    static Rig sleeper;
    if (!check(sleeper.init(), "sleep configure")) return;
    sleeper.run(pedals(0.0f), 5.0f);
    check((sleeper.telemetry().flags & AGES_VEHICLE_TELEMETRY_ASLEEP) != 0, "sleeps at rest");
    check((sleeper.forces.flags & AGES_VEHICLE_FORCE_ASLEEP) != 0, "asleep force flag");
    sleeper.run(pedals(1.0f), 1.0f);
    check((sleeper.telemetry().flags & AGES_VEHICLE_TELEMETRY_ASLEEP) == 0 && sleeper.body.forward_speed() > 10.0f,
          "throttle wakes it", sleeper.body.forward_speed(), 10.0);
}

struct Sprint {
    float seconds, metres, brake_seconds, brake_metres;
    SimVec3 end_pos, end_vel;
};

Sprint sprint(Rig& rig)
{
    Sprint s = {};
    rig.run(pedals(0.0f), 3.0f);
    const float x0 = rig.body.pos.x;
    int steps = 0;
    while (rig.body.forward_speed() < kHundredKmh && steps < 3600) {
        rig.step(pedals(1.0f));
        ++steps;
    }
    s.seconds = steps * kDt;
    s.metres = (rig.body.pos.x - x0) * 0.01f;
    const float x1 = rig.body.pos.x;
    int brake_steps = 0;
    // Ends at the wrong-direction threshold, below which the brake reverses.
    while (rig.body.forward_speed() > 100.0f && brake_steps < 3600) {
        rig.step(pedals(0.0f, 1.0f));
        ++brake_steps;
    }
    s.brake_seconds = brake_steps * kDt;
    s.brake_metres = (rig.body.pos.x - x1) * 0.01f;
    s.end_pos = rig.body.pos;
    s.end_vel = rig.body.velocity;
    return s;
}

void acceleration_and_braking()
{
    static Rig first;
    static Rig second;
    if (!check(first.init() && second.init(), "sprint configure")) return;
    const Sprint a = sprint(first);
    const Sprint b = sprint(second);
    // No golden values yet: record these numbers here after the first run.
    check(a.seconds > 0.0f && a.seconds < 59.0f && std::isfinite(a.metres), "0-100 km/h (s, m)", a.seconds, a.metres);
    check(a.brake_seconds > 0.0f && a.brake_seconds < 59.0f && a.brake_metres > 0.0f, "100-0 km/h (s, m)",
          a.brake_seconds, a.brake_metres);
    check(std::memcmp(&a, &b, sizeof(a)) == 0, "sprint repeats to the bit");
}

void gears()
{
    static Rig rig;
    if (!check(rig.init(), "gears configure")) return;
    // The default shift point: below max_rpm, so an untouched gearbox shifts up.
    check(rig.sedan.transmission.change_up_rpm == 4000.0f, "default shift-up rpm", rig.sedan.transmission.change_up_rpm,
          4000.0f);
    rig.run(pedals(0.0f), 3.0f);

    int sequence[8] = {};
    int count = 0;
    bool power_in_change = false;
    for (int i = 0; i < 1800 && count < 3; ++i) {
        rig.step(pedals(1.0f));
        const SimTelemetry t = rig.telemetry();
        if (t.gear != 0 && (count == 0 || sequence[count - 1] != t.gear)) sequence[count++] = t.gear;
        if (t.gear == 0 && t.target_gear != 0 && (rig.out[2].drive_torque != 0.0f || rig.out[3].drive_torque != 0.0f)) {
            power_in_change = true;
        }
    }
    check(count == 3 && sequence[0] == 1 && sequence[1] == 2 && sequence[2] == 3, "shifts 1, 2, 3", count,
          sequence[count > 0 ? count - 1 : 0]);
    check(!power_in_change, "no drive torque during a gear change");
}

void corner()
{
    static Rig rig;
    if (!check(rig.init(), "corner configure")) return;
    rig.run(pedals(0.0f), 3.0f);
    const float target = 1111.1f; // 40 km/h
    float rates[60] = {};
    for (int i = 0; i < 900; ++i) {
        float throttle = (target - rig.body.forward_speed()) * 0.01f + 0.2f;
        throttle = throttle < 0.0f ? 0.0f : (throttle > 1.0f ? 1.0f : throttle);
        rig.step(pedals(throttle, 0.0f, i > 360 ? 0.3f : 0.0f));
        if (i >= 840) rates[i - 840] = rig.body.omega.z;
    }
    float mean = 0.0f;
    for (float r : rates) mean += r / 60.0f;
    float variance = 0.0f;
    for (float r : rates) variance += (r - mean) * (r - mean) / 60.0f;
    const float sigma = std::sqrt(variance);
    // Positive steering turns toward +Y, a positive yaw rate.
    check(mean > 0.05f, "corner turns right (rad/s)", mean, 0.05);
    check(sigma < 0.01f * std::fabs(mean), "corner yaw rate steady (sigma, mean)", sigma, mean);
    check(mean != 0.0f, "corner radius (m)", mean != 0.0f ? rig.body.speed() / std::fabs(mean) * 0.01f : 0.0f);
}

void reverse()
{
    static Rig rig;
    if (!check(rig.init(), "reverse configure")) return;
    rig.run(pedals(0.0f), 3.0f);
    rig.run(pedals(0.0f, 1.0f), 5.0f);
    check(rig.telemetry().gear == -1, "brake at a standstill selects reverse", rig.telemetry().gear, -1);
    check(rig.body.forward_speed() < -100.0f, "drives backwards (cm/s)", rig.body.forward_speed(), -100.0);
}

void airborne()
{
    static Rig rig;
    if (!check(rig.init(), "airborne configure")) return;
    rig.world.airborne = true;
    bool spring = false;
    bool contact = false;
    float fastest = 0.0f;
    for (int i = 0; i < 180; ++i) {
        rig.step(pedals(1.0f));
        for (int w = 0; w < 4; ++w) {
            spring |= rig.out[w].spring_force != 0.0f;
            contact |= (rig.out[w].flags & AGES_VEHICLE_WHEEL_STATE_IN_CONTACT) != 0;
            fastest = std::fmax(fastest, std::fabs(rig.out[w].angular_velocity));
        }
    }
    check(!spring && !contact, "airborne: no suspension force or contact");
    check(fastest > 0.0f && fastest <= 60.0f, "airborne: spin is limited (rad/s)", fastest, 60.0);
    check((rig.telemetry().flags & AGES_VEHICLE_TELEMETRY_IN_AIR) != 0, "airborne: in-air flag");
}

} // namespace

int main()
{
    setup_values();
    rest_and_sleep();
    acceleration_and_braking();
    gears();
    corner();
    reverse();
    airborne();
    return failures() ? 1 : 0;
}
