// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "camera_test.hpp"

int main()
{
    test::section("easing end points and midpoints", [] {
        for (int e = 0; e < AGES_CAMERA_EASING_COUNT; ++e) {
            CHECK_NEAR(ages_camera_epic_easing(e, 0.0f), 0.0, 2e-3);
            CHECK_NEAR(ages_camera_epic_easing(e, 1.0f), 1.0, 2e-3);
        }
        CHECK_NEAR(ages_camera_epic_easing(AGES_CAMERA_EASING_QUAD_IN, 0.5f), 0.25, 1e-5);
        CHECK_NEAR(ages_camera_epic_easing(AGES_CAMERA_EASING_CUBIC_OUT, 0.5f), 0.875, 1e-5);
        CHECK_NEAR(ages_camera_epic_easing(AGES_CAMERA_EASING_SINE_INOUT, 0.5f), 0.5, 1e-5);
    });
    test::section("a linear blend step finishes at its duration", [] {
        ages_camera_blend b = {};
        b.type = AGES_CAMERA_BLEND_LINEAR;
        b.duration = 2.0f;
        float time = 0.0f;
        uint32_t finished = 0;
        CHECK_NEAR(ages_camera_epic_blend_step(&b, &time, 0.5f, &finished), 0.25, 1e-6);
        CHECK(!finished);
        CHECK_NEAR(ages_camera_epic_blend_step(&b, &time, 5.0f, &finished), 1.0, 1e-6);
        CHECK(finished);
    });
    return test::done();
}
