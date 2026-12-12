// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Wheel: radius 30 cm, mass 20 kg (inertia 0.5*20*30^2 = 9000), friction
// multiplier 2, cornering stiffness 1000, mass per wheel 250 kg, dt 0.01 s.
#include "epic/core/wheel.hpp"
#include "test_core_support.hpp"

namespace v = ages::vehicle;
using coretest::section;

namespace {

const double kPiD = 3.14159265358979323846;
const float kDt = 0.01f;

v::WheelConfig config()
{
    v::WheelConfig c;
    c.WheelRadius = 30.f;
    c.WheelMass = 20.f;
    c.FrictionMultiplier = 2.f;
    c.CorneringStiffness = 1000.f;
    return c;
}

// One step: load (grip = 2 load at friction 1), ground velocity, torques.
void step(v::WheelSim& w, float load, float vx, float vy, float drive, float brake)
{
    w.SetSurfaceFriction(1.f);
    w.SetWheelLoadForce(load);
    w.SetVehicleGroundSpeed(v::vec3(vx, vy, 0));
    w.SetDriveTorque(drive);
    w.SetBrakeTorque(brake);
    w.Simulate(kDt);
}

} // namespace

int main()
{
    section("vehicle core wheel: brake force clamped to the stopping force", [] {
        const v::WheelConfig c = config();
        // stop force |m K Vx / dt| = 250*0.4*100/0.01 = 1e6; brake force 6e7/30 = 2e6
        v::WheelSim w(&c);
        step(w, 1e7f, 100.f, 0.f, 0.f, 6e7f);
        CHECK_REL(w.GetForceFromFriction().x, -1e6, 1e-6);
        v::WheelSim back(&c);
        step(back, 1e7f, -100.f, 0.f, 0.f, 6e7f);
        CHECK_REL(back.GetForceFromFriction().x, 1e6, 1e-6);
        // under the clamp the brake force passes through: 3e6/30 = 1e5
        v::WheelSim soft(&c);
        step(soft, 1e7f, 100.f, 0.f, 0.f, 3e6f);
        CHECK_REL(soft.GetForceFromFriction().x, -1e5, 1e-6);
    });

    section("vehicle core wheel: locked wheel when brake beats drive and grip", [] {
        const v::WheelConfig c = config();
        // brake force 1e5, grip 2*1000 = 2000: clipped to 2000 and locked
        v::WheelSim w(&c);
        w.SetAngularVelocity(10.f);
        step(w, 1000.f, 300.f, 0.f, 0.f, 3e6f);
        CHECK_REL(w.GetForceFromFriction().x, -2000.0, 1e-6);
        CHECK_NEAR(w.GetAngularVelocity(), 9.0, 1e-5); // omega *= 0.9
        CHECK(w.bClipping);
        // engine braking does not lock: the wheel follows the ground, 300/30 = 10
        v::WheelSim e(&c);
        e.SetAngularVelocity(8.f);
        e.SetSurfaceFriction(1.f);
        e.SetWheelLoadForce(1000.f);
        e.SetVehicleGroundSpeed(v::vec3(300, 0, 0));
        e.SetBrakeTorque(3e6f, true);
        e.Simulate(kDt);
        CHECK_NEAR(e.GetAngularVelocity(), 10.0, 1e-5);
    });

    section("vehicle core wheel: friction circle clips drive and side force", [] {
        v::WheelConfig c = config();
        // drive force 1.8e5/30 = 6000, grip 2000, slip angle pi/4 -> side 1000*pi/4
        const double fx = 6000.0, fy = 1000.0 * kPiD / 4, grip = 2000.0;
        const double clip = grip / std::sqrt(fx * fx + fy * fy);
        v::WheelSim w(&c);
        step(w, 1000.f, 100.f, 100.f, 1.8e5f, 0.f);
        CHECK_REL(w.GetForceFromFriction().x, fx * clip, 1e-5);
        CHECK_REL(w.GetForceFromFriction().y, -fy * clip, 1e-5);
        // excess torque (6000-2000)*30 spins the wheel: + 1.2e5/9000*0.01
        CHECK_NEAR(w.GetAngularVelocity(), 100.0 / 30.0 + 120000.0 / 9000.0 * 0.01, 1e-4);
        // side slip modifier scales both clipped parts
        c.SideSlipModifier = 0.5f;
        v::WheelSim m(&c);
        step(m, 1000.f, 100.f, 100.f, 1.8e5f, 0.f);
        CHECK_REL(m.GetForceFromFriction().x, fx * clip * 0.5, 1e-5);
        CHECK_REL(m.GetForceFromFriction().y, -fy * clip * 0.5, 1e-5);
        // side force never exceeds the stopping force 250*0.4*1/0.01 = 1e4
        v::WheelConfig stiff = config();
        stiff.CorneringStiffness = 2e6f; // x atan(0.01) = 2e4, over the cap
        v::WheelSim s(&stiff);
        step(s, 1e7f, 100.f, -1.f, 0.f, 0.f);
        CHECK_REL(s.GetForceFromFriction().y, 1e4, 1e-6);
    });

    section("vehicle core wheel: slip angle zero and folded", [] {
        const v::WheelConfig c = config();
        v::WheelSim w(&c);
        step(w, 1000.f, 100.f, 0.05f, 0.f, 0.f);
        CHECK(w.GetSlipAngle() == 0.f);
        CHECK(w.GetForceFromFriction().y == 0.f);
        step(w, 1000.f, -100.f, -100.f, 0.f, 0.f);
        CHECK_NEAR(w.GetSlipAngle(), kPiD / 4, 1e-6);
        CHECK(w.GetForceFromFriction().y > 0.f); // against the lateral velocity
        CHECK_NEAR(w.GetNormalizedLateralSlip(), 1.0, 1e-6); // 45 deg / 30, clamped
    });

    section("vehicle core wheel: lateral slip graph", [] {
        v::WheelConfig c = config();
        c.LateralSlipGraph.Add(v::Vec2(0, 0));
        c.LateralSlipGraph.Add(v::Vec2(10, 100));
        c.LateralSlipGraph.Add(v::Vec2(20, 50));
        v::WheelSim w(&c);
        // slip angle 5 degrees -> 50, against +y
        step(w, 1e6f, 100.f, static_cast<float>(100.0 * std::tan(5.0 * kPiD / 180.0)), 0.f, 0.f);
        CHECK_NEAR(w.GetForceFromFriction().y, -50.0, 1e-3);
    });

    section("vehicle core wheel: ABS and traction control scale 0.98", [] {
        v::WheelConfig c = config();
        c.ABSEnabled = true;
        v::WheelSim w(&c);
        step(w, 1000.f, 100.f, 0.f, 0.f, 3e6f);
        CHECK_REL(w.GetForceFromFriction().x, -0.98 * 2000.0, 1e-6);
        CHECK(w.IsABSActivated());
        CHECK(!w.bClipping);
        step(w, 1000.f, 4.f, 0.f, 0.f, 3e6f); // under 5 cm/s: limited but not flagged
        CHECK_REL(w.GetForceFromFriction().x, -0.98 * 2000.0, 1e-6);
        CHECK(!w.IsABSActivated());
        v::WheelConfig t = config();
        t.TractionControlEnabled = true;
        v::WheelSim tc(&t);
        step(tc, 1000.f, 100.f, 0.f, 1.8e5f, 0.f);
        CHECK_REL(tc.GetForceFromFriction().x, 0.98 * 2000.0, 1e-6);
    });

    section("vehicle core wheel: airborne spin limited to MaxSpinRotation", [] {
        const v::WheelConfig c = config(); // MaxSpinRotation 30
        v::WheelSim w(&c);
        step(w, 0.f, 500.f, 0.f, 2.7e8f, 0.f);
        CHECK(!w.InContact());
        CHECK_NEAR(w.GetAngularVelocity(), 30.0, 0); // clamped
        step(w, 0.f, 500.f, 0.f, 2.7e8f, 0.f);
        CHECK_NEAR(w.GetAngularVelocity(), 30.0, 0); // at the limit: no more
        CHECK(w.GetForceFromFriction().x == 0.f && w.GetForceFromFriction().y == 0.f);
        v::WheelSim slow(&c);
        step(slow, 0.f, 0.f, 0.f, 9000.f, 0.f); // 9000/9000*0.01
        CHECK_NEAR(slow.GetAngularVelocity(), 0.01, 1e-7);
    });

    section("vehicle core wheel: angular position wraps", [] {
        const v::WheelConfig c = config();
        v::WheelSim w(&c);
        w.SetAngularVelocity(1000.f);
        step(w, 0.f, 0.f, 0.f, 0.f, 0.f); // 10 rad
        CHECK_NEAR(w.GetAngularPosition(), 10.0 - 2 * kPiD, 1e-5);
        v::WheelSim r(&c);
        r.SetAngularVelocity(-1000.f);
        step(r, 0.f, 0.f, 0.f, 0.f, 0.f);
        CHECK_NEAR(r.GetAngularPosition(), -(10.0 - 2 * kPiD), 1e-5);
    });

    section("vehicle core wheel: slipping and skidding thresholds", [] {
        const v::WheelConfig c = config(); // 20 cm/s
        v::WheelSim w(&c);
        w.SetVehicleGroundSpeed(v::vec3(0, 20.f, 0));
        w.SetAngularVelocity(0.6f); // 18 cm/s
        CHECK(!w.IsSlipping());
        CHECK(!w.IsSkidding());
        w.SetAngularVelocity(1.f); // 30 cm/s
        w.SetVehicleGroundSpeed(v::vec3(0, -20.5f, 0));
        CHECK(w.IsSlipping());
        CHECK(w.IsSkidding());
    });

    section("vehicle core wheel: external torque combine", [] {
        v::WheelConfig c = config();
        for (int mode = 0; mode < 3; ++mode) {
            c.ExternalTorqueCombineMethod = static_cast<v::WheelConfig::EExternalTorqueCombineMethod>(mode);
            v::WheelSim w(&c);
            w.SetDriveTorqueOverride(500.f);
            w.SetBrakeTorqueOverride(40.f);
            step(w, 1000.f, 0.f, 0.f, 100.f, 7.f);
            const float drive[3] = {100.f, 500.f, 600.f};
            const float brake[3] = {7.f, 40.f, 47.f};
            CHECK_NEAR(w.GetDriveTorque(), drive[mode], 0);
            CHECK_NEAR(w.GetBrakeTorque(), brake[mode], 0);
            step(w, 1000.f, 0.f, 0.f, 100.f, 7.f); // additive externals are one-shot
            const float drive2[3] = {100.f, 500.f, 100.f};
            CHECK_NEAR(w.GetDriveTorque(), drive2[mode], 0);
        }
    });

    section("vehicle core wheel: normalised friction curve", [] {
        const double want = 1.125 * (1.0 - std::exp(-2.0)) - 0.025;
        CHECK_NEAR(v::WheelSim::GetNormalisedFrictionFromSlipAngle(0.1f), want, 1e-6);
        CHECK_NEAR(v::WheelSim::GetNormalisedFrictionFromSlipAngle(0.f), 0.0, 1e-6);
        CHECK_NEAR(v::WheelSim::GetNormalisedFrictionFromSlipAngle(5.f), 0.875, 1e-6); // clamped to 1
    });

    return coretest::result();
}
