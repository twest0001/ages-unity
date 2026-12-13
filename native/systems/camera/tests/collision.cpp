// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A wall answered halfway along the sweep pulls the camera halfway to the pivot
// in the same frame; no wall releases it.
#include "camera_test.hpp"

#include <cmath>

int main()
{
    test::section("same-frame push and release without interpolation", [] {
        test::Fixture fx(true, true);
        fx.move(fx.host.point(0, 0, 0));
        fx.wall = 0.5f;
        CHECK_NEAR(fx.host.scene(fx.frame(0.016f).position).z, -1.5, 1e-4);
        fx.wall = -1.0f;
        CHECK_NEAR(fx.host.scene(fx.frame(0.016f).position).z, -3.0, 1e-4);
    });
    test::section("held wall pushes in for many frames while the pivot moves, then the camera recovers", [] {
        test::Fixture fx(true, true);
        fx.move(fx.host.point(0, 0, 0));
        fx.wall = 0.25f;
        for (int i = 0; i < 30; ++i) {
            fx.move(fx.host.point(0.1f * float(i), 0, 0));
            CHECK_NEAR(fx.host.scene(fx.frame(0.016f).position).z, -0.75, 1e-4);
        }
        fx.wall = -1.0f;
        for (int i = 0; i < 5; ++i) {
            fx.move(fx.host.point(3.0f, 0, 0));
            CHECK_NEAR(fx.host.scene(fx.frame(0.016f).position).z, -3.0, 1e-4);
        }
    });
    test::section("a wall at the pivot never produces a non-finite pose, and the camera recovers after it", [] {
        test::Fixture fx(true, true);
        fx.move(fx.host.point(0, 0, 0));
        fx.wall = 0.0f;
        const ages_vec3 p = fx.host.scene(fx.frame(0.016f).position);
        CHECK(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z));
        fx.wall = -1.0f;
        CHECK_NEAR(fx.host.scene(fx.frame(0.016f).position).z, -3.0, 1e-4);
    });
    return test::done();
}
