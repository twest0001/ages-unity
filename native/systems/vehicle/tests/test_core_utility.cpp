// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "epic/core/vehicle_utility.hpp"
#include "test_core_support.hpp"

namespace v = ages::vehicle;
using coretest::section;

namespace {
const double kPiD = 3.14159265358979323846;
}

int main()
{
    section("vehicle core utility: units", [] {
        CHECK_NEAR(v::RPMToOmega(3000.f), 3000.0 * kPiD / 30.0, 1e-3);
        CHECK_NEAR(v::OmegaToRPM(v::RPMToOmega(1234.f)), 1234.0, 1e-3);
        CHECK_NEAR(v::CmSToMPH(1000.f), 1000.0 * 2236.94185 / 100000.0, 1e-4);
        CHECK_NEAR(v::CmSToKmH(1000.f), 36.0, 1e-4);
        CHECK_NEAR(v::TorqueMToCm(3.f), 30000.0, 0.0);
        CHECK_NEAR(v::Cm2ToM2(180.f * 140.f), 2.52, 1e-6);
        CHECK_NEAR(v::MToCm(2.5f), 250.0, 0.0);
    });

    section("vehicle core utility: slip angle", [] {
        CHECK(v::VehicleUtility::CalculateSlipAngle(0.05f, 10.f) == 0.f);
        CHECK(v::VehicleUtility::CalculateSlipAngle(-0.05f, 10.f) == 0.f);
        CHECK_NEAR(v::VehicleUtility::CalculateSlipAngle(0.051f, 0.f), kPiD / 2, 1e-6);
        CHECK_NEAR(v::VehicleUtility::CalculateSlipAngle(1.f, 1.f), kPiD / 4, 1e-6);
        CHECK_NEAR(v::VehicleUtility::CalculateSlipAngle(1.f, -1.f), kPiD / 4, 1e-6);  // 3pi/4 folded
        CHECK_NEAR(v::VehicleUtility::CalculateSlipAngle(-1.f, -1.f), kPiD / 4, 1e-6);
        CHECK_NEAR(v::VehicleUtility::CalculateSlipAngle(-100.f, 0.f), kPiD / 2, 1e-6);
    });

    section("vehicle core utility: graphs", [] {
        v::Graph g;
        CHECK(g.IsEmpty());
        CHECK(g.EvaluateY(3.f) == 0.f);
        g.Add(v::Vec2(0, 1));
        g.Add(v::Vec2(10, 0.5f));
        g.Add(v::Vec2(20, 0.25f));
        CHECK_NEAR(g.EvaluateY(-1.f), 1.0, 0);
        CHECK_NEAR(g.EvaluateY(5.f), 0.75, 1e-6);
        CHECK_NEAR(g.EvaluateY(15.f), 0.375, 1e-6);
        CHECK_NEAR(g.EvaluateY(25.f), 0.25, 0);
        CHECK_NEAR(g.EvaluateY(NAN), 1.0, 0);
        v::Graph full;
        for (int i = 0; i < 70; ++i) full.Add(v::Vec2(static_cast<float>(i), 1.f));
        CHECK(full.Num() == 64);
        CHECK(full.Dropped() == 6);
        CHECK_NEAR(full.EvaluateY(100.f), 1.0, 0);

        v::NormalisedGraph n;
        CHECK(n.GetValue(1.f) == 0.f);
        n.AddNormalized(0.f);
        n.AddNormalized(0.5f);
        n.AddNormalized(1.f);
        // 3 points over 0..6000, peak 300
        CHECK_NEAR(n.GetValue(1500.f, 6000.f, 300.f), 75.0, 1e-4);
        CHECK_NEAR(n.GetValue(3000.f, 6000.f, 300.f), 150.0, 1e-4);
        CHECK_NEAR(n.GetValue(6000.f, 6000.f, 300.f), 300.0, 1e-4);
        CHECK_NEAR(n.GetValue(9000.f, 6000.f, 300.f), 300.0, 1e-4);
        CHECK_NEAR(n.GetValue(-100.f, 6000.f, 300.f), 0.0, 1e-4);
    });

    section("vehicle core utility: turn radius", [] {
        const float r = v::VehicleUtility::TurnRadiusFromThreePoints(v::vec3(100, 0, 0), v::vec3(0, 100, 0),
                                                                     v::vec3(-100, 0, 0));
        CHECK_NEAR(r, 100.0, 1e-2);
        const float line = v::VehicleUtility::TurnRadiusFromThreePoints(v::vec3(0, 0, 0), v::vec3(10, 0, 0),
                                                                        v::vec3(20, 0, 0));
        CHECK_NEAR(line, 0.0, 0);
    });

    section("vehicle core utility: performance measure", [] {
        // 5 m/s^2 from rest, dt 0.01: v = 5n cm/s, x = 250 (0.01 n)^2.
        // Starts at n = 1 (5 cm/s >= 0.1 MPH), ends at the first v >= 30 MPH
        // = 1341.12 cm/s, n = 269: 2.68 s, x(269) - x(1) = 1809.0 cm.
        v::PerformanceMeasure perf;
        CHECK(perf.GetNumMeasures() == 5);
        for (int n = 0; n < 300; ++n) {
            const float t = 0.01f * static_cast<float>(n);
            perf.Update(0.01f, v::vec3(250.f * t * t, 0, 0), 5.f * static_cast<float>(n));
        }
        const v::TimeAndDistanceMeasure& m = perf.GetMeasure(0);
        CHECK(m.IsComplete());
        CHECK_NEAR(m.GetTimeResultSeconds(), 2.68, 1e-4);
        CHECK_NEAR(m.GetDistanceResultMiles(), 1809.0 * 0.0000062137119224, 1e-6);
        CHECK(!perf.GetMeasure(1).IsComplete()); // 60 MPH not reached
        char text[128];
        m.ToString(text, sizeof text);
        CHECK(text[0] == '0');
    });

    return coretest::result();
}
