// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "epic/core/steering.hpp"
#include "test_core_support.hpp"

namespace v = ages::vehicle;
using coretest::section;

namespace {

const double kPiD = 3.14159265358979323846;

double deg(double rad) { return rad * 180.0 / kPiD; }
double rad(double d) { return d * kPiD / 180.0; }

// The Ackermann linkage written out for track T and wheelbase W (cm), input u
// in -1..1 (the rack moves 10 u). Returns left and right wheel angles in
// degrees, relative to the rest angle.
void linkage(double T, double W, double u, double* left, double* right)
{
    const double beta = std::atan2(T * 0.5, W);
    const double R = T / 8.0;
    const double H = R * std::cos(beta);
    const double S = T - 2.0 * R * std::sin(beta);
    const double r1 = S * 0.5, r2 = R, c2x = T * 0.5, c2y = H;
    auto side = [&](double input) {
        const double vx = c2x - input, vy = c2y;
        const double angle = std::atan2(vy, vx);
        const double d = std::hypot(vx, vy);
        const double ix = (d * d - r2 * r2 + r1 * r1) / (2 * d);
        const double k = d * d - r2 * r2 + r1 * r1;
        const double iy = -std::sqrt(4 * d * d * r1 * r1 - k * k) / (2 * d);
        const double ax = std::cos(angle) * ix - std::sin(angle) * iy;
        const double ay = std::sin(angle) * ix + std::cos(angle) * iy;
        const double px = input + ax, py = ay;
        return deg(std::atan2(c2x - px, c2y - py));
    };
    const double rest = side(0.0);
    *left = side(-10.0 * u) - rest; // the left side is mirrored
    *right = side(10.0 * u) - rest;
}

} // namespace

int main()
{
    section("vehicle core steering: single angle and angle ratio", [] {
        v::SteeringConfig c;
        c.SteeringType = v::ESteerType::SingleAngle;
        c.TrackWidth = 160.f;
        c.WheelBase = 270.f;
        v::SteeringSim s(&c);
        CHECK_NEAR(s.GetSteeringAngle(0.5f, 40.f, -1.f), 20.0, 1e-5);
        CHECK_NEAR(s.GetSteeringAngle(0.5f, 40.f, 1.f), 20.0, 1e-5);

        c.SteeringType = v::ESteerType::AngleRatio;
        c.AngleRatio = 0.7f;
        // turning right: the right (inside) wheel gets the full angle, the left 0.7 of it
        CHECK_NEAR(s.GetSteeringAngle(0.5f, 40.f, 1.f), 20.0, 1e-5);
        CHECK_NEAR(s.GetSteeringAngle(0.5f, 40.f, -1.f), 14.0, 1e-5);
        CHECK_NEAR(s.GetSteeringAngle(-0.5f, 40.f, -1.f), -20.0, 1e-5);
        CHECK_NEAR(s.GetSteeringAngle(-0.5f, 40.f, 1.f), -14.0, 1e-5);
    });

    section("vehicle core steering: Ackermann, track 160, wheelbase 270", [] {
        v::SteeringConfig c;
        c.SteeringType = v::ESteerType::Ackermann;
        c.TrackWidth = 160.f;
        c.WheelBase = 270.f;
        v::SteeringSim s(&c);

        double fl, fr;
        linkage(160, 270, 1.0, &fl, &fr);
        const double max_angle = std::fmax(std::fabs(fl), std::fabs(fr));
        CHECK_NEAR(rad(s.Ackermann.GetMaxAckermanAngle()), rad(max_angle), 1e-4);

        for (double u : {0.25, 0.6, 1.0}) {
            double l, r;
            linkage(160, 270, u, &l, &r);
            float gl, gr;
            s.Ackermann.CalculateAkermannAngle(static_cast<float>(u), gl, gr);
            CHECK_NEAR(rad(gl), rad(l), 1e-4);
            CHECK_NEAR(rad(gr), rad(r), 1e-4);
            // wheel angles for max steer 35: the sim passes -input to the linkage
            double ml, mr;
            linkage(160, 270, -u, &ml, &mr);
            CHECK_NEAR(rad(s.GetSteeringAngle(static_cast<float>(u), 35.f, -1.f)), rad(-ml * 35.0 / max_angle), 1e-4);
            CHECK_NEAR(rad(s.GetSteeringAngle(static_cast<float>(u), 35.f, 1.f)), rad(mr * 35.0 / max_angle), 1e-4);
        }
        // the inside wheel turns more
        CHECK(std::fabs(s.GetSteeringAngle(1.f, 35.f, 1.f)) > std::fabs(s.GetSteeringAngle(1.f, 35.f, -1.f)));
        CHECK(s.GetSteeringAngle(1.f, 35.f, 1.f) > 0.f);
    });

    section("vehicle core steering: speed curve", [] {
        v::SteeringConfig c;
        c.SpeedVsSteeringCurve.Add(v::Vec2(0, 1));
        c.SpeedVsSteeringCurve.Add(v::Vec2(20, 0.8f));
        c.SpeedVsSteeringCurve.Add(v::Vec2(40, 0.6f));
        const v::SteeringSim s(&c);
        CHECK_NEAR(s.GetSteeringFromVelocity(10.f), 0.9, 1e-6);
        CHECK_NEAR(s.GetSteeringFromVelocity(100.f), 0.6, 1e-6);
    });

    return coretest::result();
}
