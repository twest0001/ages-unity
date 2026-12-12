// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Engine, transmission and differential.
#include "epic/core/engine.hpp"
#include "epic/core/transmission.hpp"
#include "test_core_support.hpp"

namespace v = ages::vehicle;
using coretest::section;

namespace {

const double kPiD = 3.14159265358979323846;

// 11 points over 0..6000 RPM (600 apart), peak 300 N*m
v::EngineConfig engine_config()
{
    v::EngineConfig c;
    const float y[11] = {0.4f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f, 1.0f, 0.95f, 0.9f, 0.8f, 0.7f};
    for (float value : y) c.TorqueCurve.AddNormalized(value);
    c.MaxTorque = 300.f;
    c.MaxRPM = 6000;
    c.EngineIdleRPM = 1200;
    c.EngineRevUpMOI = 5.f;
    c.EngineRevDownRate = 600.f;
    return c;
}

v::TransmissionConfig box()
{
    v::TransmissionConfig c;
    for (float r : {2.85f, 2.02f, 1.35f, 1.0f}) c.ForwardRatios.Add(r);
    c.ReverseRatios.Add(2.86f);
    c.ReverseRatios.Add(2.0f);
    c.FinalDriveRatio = 3.08f;
    c.ChangeUpRPM = 4500;
    c.ChangeDownRPM = 2000;
    c.GearChangeTime = 0.5f;
    c.TransmissionEfficiency = 0.9f;
    return c;
}

} // namespace

int main()
{
    section("vehicle core engine: torque curve lookup", [] {
        const v::EngineConfig c = engine_config();
        v::EngineSim e(&c);
        const float rpm[10] = {0, 600, 1200, 1500, 2400, 3000, 3600, 3900, 5400, 5999.5f};
        const float want[10] = {180, 180, 180, 195, 240, 270, 300, 292.5f, 240, 0};
        for (int i = 0; i < 10; ++i) CHECK_NEAR(e.GetTorqueFromRPM(rpm[i]), want[i], 1e-3);
        CHECK_NEAR(e.GetTorqueFromRPM(600.f, false), 150.0, 1e-3); // not raised to idle
        e.StopEngine();
        CHECK(e.GetTorqueFromRPM(3000.f) == 0.f);
        CHECK(e.GetEngineTorque() == 0.f);
        CHECK(e.GetEngineRPM() == 0.f);
    });

    section("vehicle core engine: free rev and idle floor", [] {
        const v::EngineConfig c = engine_config();
        const double idle = 1200 * kPiD / 30, max = 6000 * kPiD / 30;
        v::EngineSim e(&c);
        e.SetEngineRPM(true, 0.f);
        e.Simulate(0.01f); // from 0: floored at idle
        CHECK_NEAR(e.GetEngineOmega(), idle, 1e-3);
        CHECK_NEAR(e.GetEngineRPM(), 1200, 1e-2);

        e.SetThrottle(1.5f); // clamped to 1
        e.Simulate(0.01f);
        double w = idle + 180.0 * 0.01 / 5.0;
        w -= 600.0 * std::pow((w - 0.5 * idle) / max, 2) * 0.01;
        CHECK_NEAR(e.GetEngineOmega(), w, 1e-3);
        CHECK_NEAR(e.GetEngineRevRate(), (w - idle) / 0.01, 1e-1);

        e.SetThrottle(0.f);
        e.SetEngineOmega(400.f);
        e.Simulate(0.01f);
        w = 400.0 - 600.0 * std::pow((400.0 - 0.5 * idle) / max, 2) * 0.01;
        CHECK_NEAR(e.GetEngineOmega(), w, 1e-3);

        e.SetEngineOmega(10.f);
        e.Simulate(0.01f);
        CHECK_NEAR(e.GetEngineOmega(), idle, 1e-3);

        // in gear the speed chases the wheels: omega += (target - omega) 4 dt
        e.SetEngineRPM(false, -3000.f);
        e.Simulate(0.01f);
        w = idle + (3000 * kPiD / 30 - idle) * 4.0 * 0.01;
        CHECK_NEAR(e.GetEngineOmega(), w, 1e-3);

        // a restore sets the RPM the next lookup uses
        v::EngineSim r(&c);
        r.RestoreEngineOmega(static_cast<float>(3000 * kPiD / 30));
        CHECK_NEAR(r.GetEngineRPM(), 3000, 1e-2);
        CHECK_NEAR(r.GetTorqueFromRPM(), 270.0, 1e-2);
    });

    section("vehicle core transmission: ratios and torque", [] {
        const v::TransmissionConfig c = box();
        v::TransmissionSim t(&c);
        CHECK_REL(t.GetGearRatio(1), 2.85 * 3.08, 1e-6);
        CHECK_REL(t.GetGearRatio(-1), -2.86 * 3.08, 1e-6);
        CHECK(t.GetGearRatio(0) == 0.f);
        CHECK_REL(t.GetGearRatio(9), 3.08, 1e-6);      // clamped to 4th
        CHECK_REL(t.GetGearRatio(-9), -2.0 * 3.08, 1e-6);
        t.SetGear(1, true);
        CHECK_REL(t.GetTransmissionTorque(300.f), 300 * 2.85 * 3.08 * 0.9, 1e-6);
        CHECK_REL(t.GetEngineRPMFromWheelRPM(100.f), 100 * 2.85 * 3.08, 1e-6);
        CHECK_REL(t.GetTransmissionRPM(877.8f, 1), 877.8 / (2.85 * 3.08), 1e-6);
        CHECK(t.GetTransmissionRPM(877.8f, 0) == 0.f);
    });

    section("vehicle core transmission: automatic shifts through neutral", [] {
        const v::TransmissionConfig c = box(); // change time 0.5, steps of 0.125
        v::TransmissionSim t(&c);
        t.SetGear(1, true);
        t.SetEngineRPM(4500.f);
        t.Simulate(0.125f); // shift starts: neutral, 0.375 left
        for (int i = 0; i < 2; ++i) {
            CHECK(t.GetCurrentGear() == 0);
            CHECK(t.GetTargetGear() == 2);
            CHECK(t.IsOutOfGear());
            t.Simulate(0.125f);
        }
        CHECK(t.GetCurrentGear() == 0);
        t.Simulate(0.125f);
        CHECK(t.GetCurrentGear() == 2);
        CHECK(!t.IsCurrentlyChangingGear());

        t.SetEngineRPM(2000.f); // at ChangeDownRPM: down
        t.Simulate(1.0f);
        CHECK(t.GetCurrentGear() == 1);
        t.SetEngineRPM(500.f); // never below first
        t.Simulate(1.0f);
        CHECK(t.GetCurrentGear() == 1);

        t.SetAllowedToChangeGear(false);
        t.SetEngineRPM(6000.f);
        t.Simulate(1.0f);
        CHECK(t.GetCurrentGear() == 1);

        // reverse mirrors the forward rules
        t.SetAllowedToChangeGear(true);
        t.SetGear(-1, true);
        t.SetEngineRPM(4600.f);
        t.Simulate(1.0f);
        CHECK(t.GetCurrentGear() == -2);
        t.SetEngineRPM(1000.f);
        t.Simulate(1.0f);
        CHECK(t.GetCurrentGear() == -1);

        // 5.9 quirk, kept: neutral over ChangeUpRPM shifts toward reverse
        t.SetGear(0, true);
        t.SetEngineRPM(5000.f);
        t.Simulate(1.0f);
        CHECK(t.GetCurrentGear() == -1);

        v::TransmissionConfig m = box();
        m.TransmissionType = v::ETransmissionType::Manual;
        v::TransmissionSim manual(&m);
        manual.SetGear(1, true);
        manual.SetEngineRPM(9000.f);
        manual.Simulate(1.0f);
        CHECK(manual.GetCurrentGear() == 1);
        manual.ChangeUp();
        CHECK(manual.GetCurrentGear() == 0 && manual.GetTargetGear() == 2);
    });

    section("vehicle core differential: torque split and powered wheels", [] {
        v::WheelConfig configs[4];
        v::WheelSim wheels[4];
        for (int i = 0; i < 4; ++i) {
            configs[i].AxleType = i < 2 ? v::WheelConfig::Front : v::WheelConfig::Rear;
            configs[i].EngineEnabled = (i == 2 || i == 3 || i == 0);
            wheels[i] = v::WheelSim(&configs[i]);
        }
        auto ratio = [&](v::EDifferentialType type, float split, int wheel) {
            v::DifferentialConfig d;
            d.DifferentialType = type;
            d.FrontRearSplit = split;
            const v::DifferentialSim sim(&d);
            return v::TransmissionUtility::GetTorqueRatioForWheel(sim, wheel, wheels, 4);
        };
        using D = v::EDifferentialType;
        for (int i = 0; i < 4; ++i) {
            const bool front = i < 2;
            CHECK_NEAR(ratio(D::RearWheelDrive, 0.5f, i), front ? 0.0 : 0.5, 1e-6);
            CHECK_NEAR(ratio(D::FrontWheelDrive, 0.5f, i), front ? 0.5 : 0.0, 1e-6);
            CHECK_NEAR(ratio(D::AllWheelDrive, 0.6f, i), front ? 0.2 : 0.3, 1e-6);
            CHECK_NEAR(ratio(D::UndefinedDrive, 0.5f, i), i == 1 ? 0.0 : 1.0 / 3.0, 1e-6);
        }
        using U = v::TransmissionUtility;
        CHECK(U::IsWheelPowered(D::AllWheelDrive, wheels[1]));
        CHECK(U::IsWheelPowered(D::FrontWheelDrive, wheels[1]));
        CHECK(!U::IsWheelPowered(D::RearWheelDrive, wheels[0]));
        CHECK(!U::IsWheelPowered(D::UndefinedDrive, wheels[1]));
        CHECK(U::IsWheelPowered(D::UndefinedDrive, wheels[0]));
        CHECK(U::GetNumDrivenWheels(wheels, 4) == 3);
        CHECK(U::GetNumWheelsOnAxle(v::WheelConfig::Front, wheels, 4) == 2);
    });

    return coretest::result();
}
