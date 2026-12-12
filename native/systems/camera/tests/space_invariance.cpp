// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One script in Y-up metres and in right-handed Z-up centimetres.
#include "camera_test.hpp"

static std::vector<ages_vec3> script(bool y_up_metres)
{
    test::Fixture fx(y_up_metres, true);
    std::vector<ages_vec3> out;
    for (int i = 0; i < 90; ++i) {
        fx.move(fx.host.point(0.02f * float(i), 1.0f, 0.05f * float(i)), i > 30 && i < 60 ? "far" : nullptr);
        if (i == 10) {
            const ages_vec3 ypr = {0.7f, -0.2f, 0.0f};
            CHECK(fx.api->view_set_control_rotation(fx.ctx, fx.view, &ypr) == AGES_OK);
        }
        fx.wall = i > 45 && i < 50 ? 0.4f : -1.0f;
        out.push_back(fx.host.scene(fx.frame(1.0f / 60.0f).position));
    }
    return out;
}

int main()
{
    test::section("poses agree across host spaces", [] {
        const std::vector<ages_vec3> a = script(true), b = script(false);
        for (size_t i = 0; i < a.size(); ++i) {
            CHECK_NEAR(a[i].x, b[i].x, 1e-3);
            CHECK_NEAR(a[i].y, b[i].y, 1e-3);
            CHECK_NEAR(a[i].z, b[i].z, 1e-3);
        }
    });
    return test::done();
}
