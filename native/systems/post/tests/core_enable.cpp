// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// What turns depth of field and lens flares on, and the aperture table's size.
#include "core_test.hpp"

int main()
{
    Frame f;
    f.settings.features = AGES_POST_FEATURE_DEPTH_OF_FIELD;
    f.run(); // no focal plane and no depth blur
    CHECK((f.out.passes & AGES_POST_PASS_DEPTH_OF_FIELD) == 0u);

    f.settings.depth_of_field.depth_blur_radius_px = 10.0f; // depth blur alone
    f.run();
    CHECK((f.out.passes & AGES_POST_PASS_DEPTH_OF_FIELD) != 0u);
    CHECK(post_core_coc_radius_px(&f.settings.depth_of_field, &f.input, 1000.0f) > 0.0f);
    CHECK(f.out.sizes.dof_bokeh_lut_size == 32u);

    f.settings.depth_of_field.fstop = 2.0f;
    f.settings.depth_of_field.min_fstop = 2.0f; // wide open: a circle, no table
    f.run();
    CHECK(f.out.sizes.dof_bokeh_lut_size == 0u);

    f.settings.features = AGES_POST_FEATURE_LENS_FLARES;
    f.run(); // flares without bloom
    CHECK((f.out.passes & AGES_POST_PASS_LENS_FLARES) != 0u);
    f.settings.flares.tint[0] = f.settings.flares.tint[1] = f.settings.flares.tint[2] = 0.0f;
    f.run();
    CHECK((f.out.passes & AGES_POST_PASS_LENS_FLARES) == 0u);
    return 0;
}
