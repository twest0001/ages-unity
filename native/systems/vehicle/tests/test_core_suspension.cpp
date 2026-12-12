// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "epic/core/suspension.hpp"
#include "epic/core/suspension_utility.hpp"
#include "test_core_support.hpp"

namespace v = ages::vehicle;
using coretest::section;

namespace {

// raise 10, drop 12, spring 250, compression 20, rebound 40
v::SuspensionConfig config(int smoothing = 0)
{
    v::SuspensionConfig c;
    c.SetSuspensionMaxRaise(10.f);
    c.SetSuspensionMaxDrop(10.f);
    c.SpringRate = 250.f;
    c.CompressionDamping = 20.f;
    c.ReboundDamping = 40.f;
    c.SuspensionSmoothing = smoothing;
    return c;
}

} // namespace

int main()
{
    section("vehicle core suspension: length from the trace", [] {
        const v::SuspensionConfig c = config(); // MaxLength 20
        CHECK_NEAR(c.MaxLength, 20.0, 0);
        v::SuspensionSim s(&c);
        s.SetSuspensionLength(45.f, 30.f); // displacement 15 of 20
        CHECK_NEAR(s.GetNormalizedLength(), 0.75, 1e-6);
        CHECK_NEAR(s.GetSpringLength(), 5.0 - 20.0, 1e-6);
        CHECK_NEAR(s.GetSuspensionOffset(), 10.0 + (5.0 - 20.0), 1e-6);
        s.SetSuspensionLength(20.f, 30.f); // shorter than the radius: fully raised
        CHECK_NEAR(s.GetNormalizedLength(), 0.0, 0);
        CHECK_NEAR(s.GetSpringLength(), 0.0, 1e-6);
    });

    section("vehicle core suspension: spring and damper force", [] {
        const v::SuspensionConfig c = config();
        v::SuspensionSim s(&c);
        s.SetSuspensionLength(45.f, 30.f); // spring displacement 5, was 0: rebound side
        s.Simulate(0.01f);
        CHECK_REL(s.GetSuspensionForce(), 5.0 * 250.0 + (5.0 / 0.01) * 40.0, 1e-6); // 21250
        s.SetSuspensionLength(47.f, 30.f); // displacement 3 < 5: compression damping
        s.Simulate(0.01f);
        CHECK_REL(s.GetSuspensionForce(), 3.0 * 250.0 - (2.0 / 0.01) * 20.0, 1e-5); // -3250
        CHECK_NEAR(s.GetLastDisplacement(), 3.0, 1e-6);
        const v::SimPose id = v::pose_identity();
        CHECK_NEAR(s.GetSuspensionForceVector(id).z, s.GetSuspensionForce(), 0);
        CHECK_NEAR(s.GetSuspensionForceVector(id).x, 0, 0);
    });

    section("vehicle core suspension: smoothing ring 1..10", [] {
        for (int n = 1; n <= v::kNumSusAveraging; ++n) {
            const v::SuspensionConfig c = config(n);
            v::SuspensionSim s(&c);
            float history[25];
            for (int i = 0; i < 25; ++i) {
                const float disp = static_cast<float>((i * 7) % 11); // spring displacement 0..10
                s.SetSuspensionLength(30.f + 20.f - disp, 30.f);
                history[i] = disp - 20.f;
                const float got = s.GetSpringLength();
                const int count = i + 1 < n ? i + 1 : n;
                double total = 0;
                for (int k = 0; k < count; ++k) total += history[i - k];
                CHECK_NEAR(got, total / count, 1e-4);
            }
            CHECK(s.GetAveragingNum() == n);
        }
    });

    section("vehicle core suspension: trace start and end", [] {
        v::SuspensionConfig c = config();
        c.SetSuspensionMaxDrop(12.f);
        v::SuspensionSim s(&c);
        s.SetLocalRestingPosition(v::vec3(50, -60, -10));
        v::SimPose pose = v::pose_identity();
        pose.pos = v::vec3(100, 200, 300);
        v::SuspensionTrace t;
        s.UpdateWorldRaycastLocation(pose, 30.f, t);
        CHECK_NEAR(t.Start.x, 150, 1e-4);
        CHECK_NEAR(t.Start.y, 140, 1e-4);
        CHECK_NEAR(t.Start.z, 300, 1e-4); // rest 290, raised 10
        CHECK_NEAR(t.End.z, 248, 1e-4);   // 290 - (12 + 30)
        CHECK_NEAR(t.Length(), 52, 1e-4);
        CHECK_NEAR(s.GetTraceLength(30.f), 52, 1e-4);
        CHECK_NEAR(t.TraceDir().z, -1, 1e-6);
        // 90 degrees of yaw moves the local point (50,-60) to (60,50)
        pose.rot = v::quat_from_axis_angle(v::vec3(0, 0, 1), v::kHalfPi);
        s.UpdateWorldRaycastLocation(pose, 30.f, t);
        CHECK_NEAR(t.Start.x, 160, 1e-3);
        CHECK_NEAR(t.Start.y, 250, 1e-3);
    });

    section("vehicle core sprung masses", [] {
        float m[6];
        const float M = 1500.f;
        const v::SimVec3 four[4] = {{130, -75, -30}, {130, 75, -30}, {-130, -75, -30}, {-130, 75, -30}};
        CHECK(v::SuspensionUtility::ComputeSprungMasses(four, 4, M, m));
        for (int i = 0; i < 4; ++i) CHECK_REL(m[i], 375.0, 1e-5);

        // springs 150 ahead and 100 behind the centre of mass: a moment balance
        // gives the nearer (rear) one the larger share. 5.9 gives 900/600.
        const v::SimVec3 two[2] = {{150, 0, 0}, {-100, 0, 0}};
        CHECK(v::SuspensionUtility::ComputeSprungMasses(two, 2, M, m));
        CHECK_REL(m[0], 600.0, 1e-5);
        CHECK_REL(m[1], 900.0, 1e-5);
        CHECK_NEAR(m[0] * 150 - m[1] * 100, 0.0, 1e-4 * M * 100);

        // tricycle: 150 f = 200 r and f + 2 r = M: f = 600, r = 450
        const v::SimVec3 three[3] = {{150, 0, 0}, {-100, 80, 0}, {-100, -80, 0}};
        CHECK(v::SuspensionUtility::ComputeSprungMasses(three, 3, M, m));
        CHECK_REL(m[0], 600.0, 1e-4);
        CHECK_REL(m[1], 450.0, 1e-4);
        CHECK_REL(m[2], 450.0, 1e-4);
        CHECK_NEAR(m[0] * 150 - (m[1] + m[2]) * 100, 0.0, 1e-4 * M * 100);

        const v::SimVec3 six[6] = {{200, -90, 0}, {200, 90, 0}, {0, -90, 0}, {0, 90, 0}, {-150, -90, 0}, {-150, 90, 0}};
        CHECK(v::SuspensionUtility::ComputeSprungMasses(six, 6, M, m));
        double sum = 0, mx = 0, my = 0;
        for (int i = 0; i < 6; ++i) {
            sum += m[i];
            mx += static_cast<double>(m[i]) * six[i].x;
            my += static_cast<double>(m[i]) * six[i].y;
        }
        CHECK_REL(sum, M, 1e-5);
        CHECK_NEAR(mx, 0.0, 1e-4 * M * 200);
        CHECK_NEAR(my, 0.0, 1e-4 * M * 90);
        CHECK_REL(m[0], m[1], 1e-5);

        // positions in a space whose centre of mass is not the origin
        const v::SimVec3 shifted[2] = {{170, 5, 0}, {-80, 5, 0}};
        CHECK(v::SuspensionUtility::ComputeSprungMasses(shifted, 2, v::vec3(20, 5, 0), M, m));
        CHECK_REL(m[0], 600.0, 1e-5);

        CHECK(v::SuspensionUtility::ComputeSprungMasses(two, 1, M, m));
        CHECK_NEAR(m[0], M, 0);
        const v::SimVec3 outside[2] = {{150, 0, 0}, {100, 0, 0}};
        CHECK(!v::SuspensionUtility::ComputeSprungMasses(outside, 2, M, m));
        CHECK(!v::SuspensionUtility::ComputeSprungMasses(two, 0, M, m));
        CHECK(!v::SuspensionUtility::ComputeSprungMasses(two, 2, 0.f, m));
    });

    section("vehicle core sprung masses: 5.9 determinant quirk (not mirrored)", [] {
        // Three springs fix the masses uniquely, but with sum(x y) != 0 the
        // determinant's last term is wrong, so the moments do not balance. Kept.
        const v::SimVec3 skew[3] = {{100, 0, 0}, {-100, 100, 0}, {-100, -50, 0}};
        float m[3];
        const bool ok = v::SuspensionUtility::ComputeSprungMasses(skew, 3, 1000.f, m);
        double mx = 0, my = 0, sum = 0;
        for (int i = 0; i < 3; ++i) {
            sum += m[i];
            mx += static_cast<double>(m[i]) * skew[i].x;
            my += static_cast<double>(m[i]) * skew[i].y;
        }
        CHECK(!ok || std::fabs(mx) > 100.0 || std::fabs(my) > 100.0);
        if (ok) CHECK_REL(sum, 1000.0, 1e-4);
    });

    section("vehicle core spring damping", [] {
        const double w = std::sqrt(25000.0 / 400.0);
        CHECK_REL(v::SuspensionUtility::ComputeNaturalFrequency(25000.f, 400.f), w, 1e-6);
        CHECK_REL(v::SuspensionUtility::ComputeCriticalDamping(25000.f, 400.f), 2 * 400 * w, 1e-6);
        CHECK_REL(v::SuspensionUtility::ComputeDamping(25000.f, 400.f, 0.5f), 400 * w, 1e-6);
        CHECK_REL(v::SuspensionUtility::ComputeDamping(25000.f, 400.f, 7.f), 2 * 400 * w, 1e-6);
    });

    return coretest::result();
}
