// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Modular drivetrain: torque tree, clutch, gears, motor, suspension load,
// chassis drag and thrust. dt 0.01 s. Expected values are worked out here from
// the formulas, with the inputs listed.
#include "epic/core/modular/modular_vehicle.hpp"
#include "test_core_support.hpp"

namespace v = ages::vehicle;
namespace m = ages::vehicle::modular;
using coretest::section;

namespace {

const float kDt = 0.01f;

v::SimPose at(float x, float y, float z)
{
    v::SimPose p = v::pose_identity();
    p.pos = v::vec3(x, y, z);
    return p;
}

} // namespace

int main()
{
    section("vehicle core modular: tree indices", [] {
        const m::ChassisSettings chassis;
        const m::WheelSettings wheel;
        const m::SuspensionSettings susp;
        m::ModularVehicle car;
        CHECK(car.Add(&chassis, 0, at(0, 0, 0)) == m::kNoModule); // no parent yet
        CHECK(car.Add(&chassis, m::kNoModule, at(0, 0, 0)) == 0);
        CHECK(car.Add(&wheel, 0, at(0, 0, 0)) == 1);
        CHECK(car.Add(&susp, 1, at(0, 0, 0)) == 2);
        CHECK(car.Add(&wheel, 7, at(0, 0, 0)) == m::kNoModule);
        CHECK(!car.LinkSuspension(1, 2));
        CHECK(car.LinkSuspension(2, 1));
        CHECK(car.Num() == 3);
    });

    section("vehicle core modular: engine torque and idle floor", [] {
        // curve of 12 points over 0..6000: 1200 rpm falls between two 0.5 points
        const m::EngineSettings engine;
        m::ModularVehicle car;
        car.Add(&engine, m::kNoModule, at(0, 0, 0));
        m::Controls in;
        in.Throttle = 1.f;
        const double idle = 1200.0 * 3.14159265358979323846 / 30.0;
        car.Simulate(kDt, in);
        CHECK_NEAR(car.Get(0).DriveTorque, 150.0, 1e-3);
        CHECK_REL(car.Get(0).AngularVelocity, idle, 1e-6);
        car.Simulate(kDt, in);
        CHECK_NEAR(car.Get(0).AngularVelocity, idle + 150.0 * 0.01 / 100.0, 1e-4);
        in.Throttle = 0.f;
        car.Simulate(kDt, in);
        CHECK_NEAR(car.Get(0).BrakingTorque, 50.0, 1e-5); // engine braking
    });

    section("vehicle core modular: gears and torque split", [] {
        m::TransmissionSettings box;
        box.Automatic = false;
        const m::WheelSettings wheel;
        m::ModularVehicle car;
        car.Add(&box, m::kNoModule, at(0, 0, 0));
        car.Add(&wheel, 0, at(0, -75, 0));
        car.Add(&wheel, 0, at(0, 75, 0));
        CHECK_NEAR(car.GetGearRatio(0, 1), 2.85 * 3, 1e-5);
        CHECK_NEAR(car.GetGearRatio(0, -1), -2.86 * 3, 1e-5);
        CHECK_NEAR(car.GetGearRatio(0, 0), 0.0, 0);
        CHECK_NEAR(car.GetGearRatio(0, 9), 1.0 * 3, 1e-6); // clamped to 4th
        car.Get(0).DriveTorque = 100.f;
        car.Simulate(kDt, m::Controls());
        CHECK_REL(car.Get(1).DriveTorque, 100.0 * 2.85 * 3 / 2, 1e-5);
        CHECK_REL(car.Get(2).DriveTorque, 100.0 * 2.85 * 3 / 2, 1e-5);
        // neutral for GearChangeTime after a shift
        car.SetGear(0, 2);
        CHECK(car.Get(0).CurrentGear == 0 && car.Get(0).TargetGear == 2);
        for (int i = 0; i < 52; ++i) car.Simulate(kDt, m::Controls());
        CHECK(car.Get(0).CurrentGear == 2);
    });

    section("vehicle core modular: open clutch passes no torque", [] {
        const m::EngineSettings engine;
        const m::ClutchSettings clutch;
        m::TransmissionSettings box;
        box.Automatic = false;
        m::ModularVehicle car;
        car.Add(&engine, m::kNoModule, at(0, 0, 0));
        car.Add(&clutch, 0, at(0, 0, 0));
        car.Add(&box, 1, at(0, 0, 0));
        m::Controls in;
        in.Throttle = 1.f;
        in.Clutch = 1.f;
        car.Simulate(kDt, in);
        car.Simulate(kDt, in);
        CHECK_NEAR(car.Get(1).ClutchValue, 0.0, 0);
        CHECK_NEAR(car.Get(2).DriveTorque, 0.0, 0);
    });

    section("vehicle core modular: motor at rest", [] {
        // 5.9 curve: at 0 rpm the normalised torque is -1 - 1 = -2
        const m::MotorSettings motor;
        m::ModularVehicle car;
        car.Add(&motor, m::kNoModule, at(0, 0, 0));
        m::Controls in;
        in.Throttle = 1.f;
        car.Simulate(kDt, in);
        CHECK_NEAR(car.Get(0).DriveTorque, -200.0, 1e-4);
        CHECK_NEAR(car.Get(0).AngularVelocity, -2.0, 1e-5);
    });

    section("vehicle core modular: suspension loads its wheel", [] {
        const m::WheelSettings wheel;
        m::SuspensionSettings susp;
        susp.MaxLength = 10.f;
        m::ModularVehicle car;
        car.Add(&wheel, m::kNoModule, at(0, 0, 0));
        car.Add(&susp, 0, at(0, 0, 0)); // a child, so it runs before the wheel
        car.LinkSuspension(1, 0);
        car.SetSpringLength(1, 8.f);
        CHECK_NEAR(car.GetSpringLength(1), -8.0, 1e-6);
        CHECK_NEAR(car.GetSuspensionMovement(1).z, -3.0, 1e-5); // -(-1) * (5 + -8)
        v::SimVec3 start, end;
        car.GetTraceEndpoints(1, v::pose_identity(), v::zero_vector(), 30.f, kDt, 1.f, start, end);
        CHECK_NEAR(start.z, 5.0, 1e-5); // raised 5
        CHECK_NEAR(end.z, -35.0, 1e-5); // drop 5 + radius 30
        car.Simulate(kDt, m::Controls());
        // first step: 2*1 - (0-2)/0.01*0.9 = 182, times 100
        CHECK_REL(car.Get(0).ForceIntoSurface, 18200.0, 1e-5);
        CHECK(car.Get(0).TouchingGround);
        car.Simulate(kDt, m::Controls());
        CHECK_REL(car.Get(0).ForceIntoSurface, 200.0, 1e-5);
    });

    section("vehicle core modular: chassis drag and damping", [] {
        const m::ChassisSettings chassis;
        m::ModularVehicle car;
        car.Add(&chassis, m::kNoModule, at(0, 0, 0));
        car.SetBodyState(v::vec3(1000, 0, 0), v::vec3(0, 0, 1), v::vec3(0, 0, 0));
        car.Simulate(kDt, m::Controls());
        CHECK(car.NumForces() == 2);
        // 10 m/s: 100 * 1.225 * 0.5 * 2 m^2 * 0.5 = 61.25 N, times 100
        CHECK_REL(car.GetForce(0).Force.x, -6125.0, 1e-5);
        CHECK(car.GetForce(1).IsTorque);
        CHECK_REL(car.GetForce(1).Force.z, -1e7, 1e-6);
    });

    section("vehicle core modular: thruster", [] {
        m::ThrusterSettings thr;
        thr.MaxThrustForce = 1000.f;
        m::ModularVehicle car;
        car.Add(&thr, m::kNoModule, at(-100, 0, 0));
        m::Controls in;
        in.Throttle = 0.5f;
        car.Simulate(kDt, in);
        CHECK(car.NumForces() == 1);
        CHECK_NEAR(car.GetForce(0).Force.x, 500.0, 1e-3);
        CHECK_NEAR(car.GetForce(0).Position.x, -100.0, 1e-5);
        car.Get(0).Enabled = false;
        car.Simulate(kDt, in);
        CHECK(car.NumForces() == 0);
    });

    return coretest::result();
}
