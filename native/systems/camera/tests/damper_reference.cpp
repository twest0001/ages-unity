// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The critical damper against its closed form x(t) = (x0 + (v0 + w x0) t) e^(-w t).
#include "camera_test.hpp"

int main()
{
    test::section("free critical damper follows the closed form at any step size", [] {
        const float w = 4.0f;
        for (float dt : {0.001f, 0.016f, 0.1f}) {
            float x = 1.0f, v = 0.0f, t = 0.0f;
            while (t < 1.0f - 1e-4f) {
                ages_camera_epic_critical_damper(w, &x, &v, 0.0f, dt);
                t += dt;
            }
            CHECK_NEAR(x, (1.0 + w * t) * exp(-double(w) * t), 2e-3);
        }
    });
    test::section("a zero step changes nothing", [] {
        float x = 2.0f, v = 3.0f;
        ages_camera_epic_critical_damper(5.0f, &x, &v, 1.0f, 0.0f);
        CHECK(x == 2.0f && v == 3.0f);
    });
    return test::done();
}
