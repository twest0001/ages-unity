// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Aerodynamics, aerofoil, thruster and arcade setups.
#include "epic/core/aerodynamics.hpp"
#include "epic/core/aerofoil.hpp"
#include "epic/core/arcade.hpp"
#include "epic/core/thrust.hpp"
#include "test_core_support.hpp"

namespace v = ages::vehicle;
using coretest::section;

namespace {
const double kPiD = 3.14159265358979323846;
}

int main()
{
    section("vehicle core aero: drag and down-force", [] {
        v::AerodynamicsConfig c;
        c.AreaMetresSquared = 2.52f;
        c.DragCoefficient = 0.3f;
        c.DownforceCoefficient = 0.4f;
        v::AerodynamicsSim a(&c);
        for (float speed : {10.f, 30.f, 60.f}) {
            const double q = 0.5 * 1.225 * 2.52 * speed * speed;
            const v::SimVec3 f = a.GetCombinedForces(speed);
            CHECK_REL(f.x, -q * 0.3, 1e-6);
            CHECK(f.y == 0.f);
            CHECK_REL(f.z, -q * 0.4, 1e-6);
            CHECK_REL(a.GetDragForceFromVelocity(speed), -q * 0.3, 1e-6);
            CHECK_REL(a.GetLiftForceFromVelocity(speed), -q * 0.4, 1e-6);
            CHECK_REL(a.GetCombinedForces(-speed).x, q * 0.3, 1e-6);
        }
        a.SetDragCoefficient(0.5f);
        a.SetDensityOfMedium(1.f);
        CHECK_REL(a.GetCombinedForces(10.f).x, -0.5 * 2.52 * 0.5 * 100, 1e-6);
    });

    section("vehicle core aerofoil: lift and drag coefficients", [] {
        v::AerofoilConfig c; // stall 16
        v::Aerofoil f(&c);
        CHECK_NEAR(f.CalcLiftCoefficient(0.f, 0.f), 0.0, 1e-6);
        CHECK_NEAR(f.CalcLiftCoefficient(8.f, 0.f), 2.0 * std::sin(kPiD / 4), 1e-6);
        CHECK_NEAR(f.CalcLiftCoefficient(16.f, 0.f), 2.0, 1e-6);
        CHECK_NEAR(f.CalcLiftCoefficient(32.f, 0.f), 0.0, 1e-5);
        CHECK_NEAR(f.CalcLiftCoefficient(33.f, 0.f), 0.0, 0);
        CHECK_NEAR(f.CalcDragCoefficient(0.f, 0.f), 0.05, 1e-6);
        CHECK_NEAR(f.CalcDragCoefficient(8.f, 0.f), 0.05 + 0.25, 1e-6);
        CHECK_NEAR(f.CalcDragCoefficient(16.f, 0.f), 1.05, 1e-6);
        CHECK_NEAR(f.CalcDragCoefficient(32.f, 0.f), 4.05, 1e-5);
        CHECK_NEAR(f.CalcDragCoefficient(100.f, 0.f), 0.05 + 25.0, 1e-4); // folded to 80
        CHECK_NEAR(f.CalcDragCoefficient(8.f, 4.f), 0.05 + std::pow(12.0 / 20.0, 2), 1e-6);
    });

    section("vehicle core aerofoil: force", [] {
        v::AerofoilConfig c;
        c.Area = 1.f; // camber 3, up +Z
        v::Aerofoil f(&c);
        const v::SimPose pose = v::pose_identity();
        const v::SimVec3 level = f.GetForce(pose, v::vec3(30, 0, 0), 0.f, 0.01f);
        const double common = 0.5 * 1.225 * 900;
        const double cl = 2.0 * std::sin(3.0 * (kPiD * 0.5) / 16.0);
        const double cd = 0.05 + std::pow(3.0 / 19.0, 2);
        CHECK_REL(level.z, common * cl, 1e-5);
        CHECK_REL(level.x, -common * cd, 1e-5);
        CHECK_NEAR(f.GetAngleOfAttack(), 0.0, 1e-5);

        const v::SimVec3 sinking = f.GetForce(pose, v::vec3(30, 0, -3), 0.f, 0.01f);
        CHECK_NEAR(f.GetAngleOfAttack(), std::asin(3.0 / std::sqrt(909.0)) * 180.0 / kPiD, 1e-4);
        CHECK(sinking.z > level.z);

        const v::SimVec3 still = f.GetForce(pose, v::vec3(0, 0, 0), 0.f, 0.01f);
        CHECK(still.x == 0.f && still.y == 0.f && still.z == 0.f);

        // control surface deflects by input * MaxControlAngle
        v::AerofoilConfig w;
        w.Area = 1.f;
        w.Camber = 0.f;
        w.MaxControlAngle = 10.f;
        w.Type = v::EAerofoilType::Wing;
        v::Aerofoil wing(&w);
        wing.SetControlSurface(0.5f);
        const v::SimVec3 lift = wing.GetForce(pose, v::vec3(30, 0, 0), 0.f, 0.01f);
        CHECK_REL(lift.z, common * 2.0 * std::sin(5.0 * (kPiD * 0.5) / 16.0), 1e-5);
        // centre of lift: (16 - 0) * 20 / 16 + 20 = 40 at zero angle -> -0.1 along X
        CHECK_NEAR(wing.CalcCentreOfLift(), 40.0, 1e-5);
        CHECK_NEAR(wing.GetCenterOfLiftOffset().x, -0.1, 1e-6);
    });

    section("vehicle core thruster", [] {
        v::ThrustConfig c;
        c.Axis = v::vec3(0, 0, 1);
        c.Offset = v::vec3(10, 0, 0);
        c.MaxThrustForce = 50000.f;
        v::ThrustSim t(&c);
        t.SetThrottle(2.f);
        t.Simulate(0.01f);
        CHECK_NEAR(t.GetThrustForce().z, 50000.0, 0);
        t.SetThrottle(-3.f);
        t.Simulate(0.01f);
        CHECK_NEAR(t.GetThrustForce().z, -50000.0, 0);
        t.SetThrottle(0.25f);
        t.Simulate(0.01f);
        CHECK_NEAR(t.GetThrustForce().z, 12500.0, 1e-3);
        CHECK_NEAR(t.GetThrustLocation().x, 10.0, 0);
        CHECK_NEAR(t.GetThrustDirection().z, 1.0, 0);
    });

    section("vehicle core arcade setups", [] {
        v::ArcadeControlConfig a;
        a.TorqueControl.RotationDamping = 9.f;
        a.TorqueControl.InitDefaults();
        a.TargetRotationControl.InitDefaults();
        a.StabilizeControl.InitDefaults();
        CHECK_NEAR(a.TorqueControl.RotationDamping, 0.02, 1e-7);
        CHECK_NEAR(a.TargetRotationControl.RotationDamping, 0.2, 1e-7);
        CHECK_NEAR(a.StabilizeControl.AltitudeHoldZ, 4.0, 0);
        CHECK_NEAR(a.StabilizeControl.PositionHoldXY, 8.0, 0);
        CHECK(!a.TorqueControl.Enabled && !a.StabilizeControl.Enabled);
        const v::TorqueControlSim sim(&a.TorqueControl);
        CHECK(&sim.Setup() == &a.TorqueControl);
    });

    return coretest::result();
}
