// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Every epic/core header together, and the parts of one vehicle in
// WheeledVehicle's fixed arrays.
#include "epic/core/simple_vehicle.hpp"
#include "epic/core/suspension_utility.hpp"
#include "test_core_support.hpp"

namespace v = ages::vehicle;
using coretest::section;

int main()
{
    section("vehicle core: wheeled vehicle container", [] {
        static v::WheelConfig wheels[4];
        static v::SuspensionConfig suspension[4];
        static v::EngineConfig engine;
        static v::TransmissionConfig transmission;
        static v::DifferentialConfig differential;
        static v::SteeringConfig steering;
        static v::AerodynamicsConfig aero;
        static v::WheeledVehicle car;

        steering.TrackWidth = 160.f;
        steering.WheelBase = 270.f;
        CHECK(!car.IsValid());
        car.Engine.Add(v::EngineSim(&engine));
        car.Transmission.Add(v::TransmissionSim(&transmission));
        car.Differential.Add(v::DifferentialSim(&differential));
        car.Steering.Add(v::SteeringSim(&steering));
        car.Aerodynamics.Add(v::AerodynamicsSim(&aero));
        for (int i = 0; i < 4; ++i) {
            car.Wheels.Add(v::WheelSim(&wheels[i]));
            car.Suspension.Add(v::SuspensionSim(&suspension[i]));
        }
        v::AxleSim axle;
        axle.Setup.WheelIndex.Add(0);
        axle.Setup.WheelIndex.Add(1);
        axle.Setup.RollbarScaling = 0.15f;
        car.Axles.Add(axle);

        CHECK(car.IsValid());
        CHECK(car.HasEngine() && car.HasTransmission());
        CHECK(!car.HasTorqueControlSetup());
        CHECK(car.Wheels.Num() == 4 && car.GetAxles().Num() == 1);
        CHECK(car.GetAxles()[0].Setup.WheelIndex.Num() == 2);
        CHECK(&car.GetWheel(3).Setup() == &wheels[3]);
        CHECK(&car.GetEngine().Setup() == &engine);
        CHECK(&car.GetSteering().Ackermann.Setup() == &steering);
    });

    return coretest::result();
}
