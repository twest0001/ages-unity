// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "core_test.hpp"

int main()
{
    Frame f;
    ages_post_dof_settings d = f.settings.depth_of_field;
    CHECK(post_core_coc_radius_px(&d, &f.input, 3.0f) == 0.0f); // focal distance 0: off

    d.focal_distance_m = 3.0f;
    CHECK_NEAR(post_core_coc_radius_px(&d, &f.input, 3.0f), 0.0, 1e-3);
    CHECK(post_core_coc_radius_px(&d, &f.input, 1.0f) < 0.0f);
    CHECK(post_core_coc_radius_px(&d, &f.input, 10.0f) > 0.0f);

    float last = -1.0e9f;
    for (float depth = 0.5f; depth < 100.0f; depth *= 1.25f) {
        const float r = post_core_coc_radius_px(&d, &f.input, depth);
        CHECK(r >= last);
        last = r;
    }

    const float infinity = post_core_coc_radius_px(&d, &f.input, 1.0e9f);
    CHECK_NEAR(post_core_coc_radius_px(&d, &f.input, 6.0f), 0.5f * infinity, 1e-3);

    ages_post_dof_settings wide = d;
    wide.fstop = 2.0f;
    CHECK_NEAR(post_core_coc_radius_px(&wide, &f.input, 10.0f), 2.0f * post_core_coc_radius_px(&d, &f.input, 10.0f), 1e-3);

    f.input.flags = AGES_POST_FRAME_ORTHOGRAPHIC;
    CHECK(post_core_coc_radius_px(&d, &f.input, 10.0f) == 0.0f);
    return 0;
}
