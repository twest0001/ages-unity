// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The arm turns with the control rotation: 3 m behind whatever it looks at.
#include "camera_test.hpp"

int main()
{
    test::section("yawing 90 degrees puts the camera 3 m to the left of the pivot", [] {
        test::Fixture fx;
        fx.move(fx.host.point(0, 0, 0));
        const ages_vec3 ypr = {float(M_PI / 2), 0.0f, 0.0f};
        CHECK(fx.api->view_set_control_rotation(fx.ctx, fx.view, &ypr) == AGES_OK);
        fx.frame(0.0f);
        CHECK(fx.api->view_set_control_rotation(fx.ctx, fx.view, &ypr) == AGES_OK);
        const ages_vec3 p = fx.host.scene(fx.frame(0.016f).position);
        CHECK_NEAR(p.x, -3.0, 1e-4);
        CHECK_NEAR(p.z, 0.0, 1e-4);
    });
    return test::done();
}
