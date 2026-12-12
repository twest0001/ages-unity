// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "src/vmath.hpp"
#include "test_core_support.hpp"

namespace v = ages::vehicle;
using coretest::section;

namespace {

const double kPiD = 3.14159265358979323846;

double exp_ulp_error(float x)
{
    const double want = std::exp(static_cast<double>(x));
    const float rounded = static_cast<float>(want);
    const double ulp = static_cast<double>(std::nextafterf(rounded, HUGE_VALF)) - static_cast<double>(rounded);
    return std::fabs(static_cast<double>(v::exp(x)) - want) / ulp;
}

} // namespace

int main()
{
    section("vehicle core vmath: exp within 2 ulp over [-20, 20]", [] {
        double worst = 0.0;
        for (int i = 0; i <= 800000; ++i) {
            const double e = exp_ulp_error(-20.0f + static_cast<float>(i) * 0.00005f);
            if (e > worst) worst = e;
        }
        std::printf("  worst exp error %.3f ulp\n", worst);
        CHECK(worst <= 2.0);
        CHECK(v::exp(0.0f) == 1.0f);
        CHECK(v::exp(200.0f) > 1e38f);
        CHECK(v::exp(-200.0f) == 0.0f);
    });

    section("vehicle core vmath: asin, acos, atan, modf", [] {
        CHECK_NEAR(v::asin(1.0f), kPiD / 2, 1e-6);
        CHECK_NEAR(v::asin(-1.0f), -kPiD / 2, 1e-6);
        CHECK_NEAR(v::asin(1.5f), kPiD / 2, 1e-6); // clamped
        CHECK_NEAR(v::acos(1.0f), 0.0, 1e-6);
        CHECK_NEAR(v::acos(-1.0f), kPiD, 1e-6);
        CHECK_NEAR(v::asin(0.5f), kPiD / 6, 1e-6);
        CHECK_NEAR(v::acos(0.5f), kPiD / 3, 1e-6);
        CHECK_NEAR(v::atan(1.0f), kPiD / 4, 1e-6);
        float whole = 0.f;
        CHECK_NEAR(v::modf(-1.75f, &whole), -0.75, 0.0);
        CHECK_NEAR(whole, -1.0, 0.0);
        CHECK_NEAR(v::modf(2.25f, &whole), 0.25, 0.0);
        CHECK_NEAR(whole, 2.0, 0.0);
    });

    section("vehicle core vmath: quaternions and poses", [] {
        const ages_vec3 pairs[][2] = {
            {{1, 0, 0}, {-1, 0, 0}},
            {{0, 0, 1}, {0, 0, -1}},
            {{0, 1, 0}, {0, -1, 0}},
            {{0.6f, 0.8f, 0}, {-0.6f, -0.8f, 0}},
            {{1, 0, 0}, {0, 1, 0}},
            {{0, 0, 1}, {0.6f, 0, 0.8f}},
        };
        for (const auto& p : pairs) {
            const ages_quat q = v::quat_find_between_normals(p[0], p[1]);
            const ages_vec3 r = v::quat_rotate(q, p[0]);
            CHECK_NEAR(r.x, p[1].x, 1e-5);
            CHECK_NEAR(r.y, p[1].y, 1e-5);
            CHECK_NEAR(r.z, p[1].z, 1e-5);
        }

        // 90 degrees about +Z takes +X to +Y (x' = cos x - sin y, y' = sin x + cos y)
        const ages_quat q = v::quat_from_axis_angle(v::vec3(0, 0, 1), static_cast<float>(kPiD / 2));
        const ages_vec3 r = v::quat_rotate(q, v::vec3(50, -60, -10));
        CHECK_NEAR(r.x, 60, 1e-4);
        CHECK_NEAR(r.y, 50, 1e-4);
        CHECK_NEAR(r.z, -10, 1e-4);
        const ages_vec3 back = v::quat_unrotate(q, r);
        CHECK_NEAR(back.x, 50, 1e-4);
        CHECK_NEAR(back.y, -60, 1e-4);

        ages_vec3 axis;
        float angle = 0.f;
        v::quat_to_axis_angle(q, &axis, &angle);
        CHECK_NEAR(axis.z, 1, 1e-5);
        CHECK_NEAR(angle, kPiD / 2, 1e-5);

        const v::SimPose pose{q, v::vec3(100, 200, 300)};
        const ages_vec3 world = v::pose_transform_position(pose, v::vec3(50, -60, -10));
        CHECK_NEAR(world.x, 160, 1e-4);
        CHECK_NEAR(world.y, 250, 1e-4);
        CHECK_NEAR(world.z, 290, 1e-4);
        const ages_vec3 local = v::pose_inverse_transform_position(pose, world);
        CHECK_NEAR(local.x, 50, 1e-3);
        CHECK_NEAR(local.y, -60, 1e-3);
        CHECK_NEAR(local.z, -10, 1e-3);

        const ages_vec3 unit = v::get_safe_normal(v::vec3(3, 4, 0));
        CHECK_NEAR(unit.x, 0.6, 1e-6);
        CHECK_NEAR(unit.y, 0.8, 1e-6);
        const ages_vec3 tiny = v::get_safe_normal(v::vec3(1e-6f, 0, 0));
        CHECK(tiny.x == 0.f && tiny.y == 0.f && tiny.z == 0.f);
        CHECK(v::is_nearly_zero(v::vec3(5e-5f, 0, 0)));
        CHECK(!v::is_nearly_zero(v::vec3(2e-4f, 0, 0)));
    });

    section("vehicle core vmath: fixed array", [] {
        v::FixedArray<int, 3> a;
        for (int i = 0; i < 5; ++i) a.Add(i);
        CHECK(a.Num() == 3);
        CHECK(a.Dropped() == 2);
        CHECK(a[2] == 2);
    });

    return coretest::result();
}
