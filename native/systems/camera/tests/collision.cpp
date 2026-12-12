// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A wall answered halfway along the sweep pulls the camera halfway to the pivot
// in the same frame; no wall releases it.
#include "camera_test.hpp"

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
    return test::done();
}
