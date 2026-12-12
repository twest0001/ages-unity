// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The same scene with 1 unit = 1 m and 1 unit = 1 cm.
#include "core_test.hpp"

int main()
{
    Frame m, cm;
    cm.meters_per_unit = 0.01f;
    Frame* both[] = {&m, &cm};
    for (Frame* f : both) {
        f->settings.features = AGES_POST_FEATURE_DEPTH_OF_FIELD;
        f->settings.depth_of_field.focal_distance_m = 3.0f;
        f->settings.depth_of_field.depth_blur_radius_px = 2.0f;
        f->run();
    }
    CHECK(m.constants.dof.coc.x == cm.constants.dof.coc.x);
    CHECK_NEAR(cm.constants.dof.coc.y, 100.0f * m.constants.dof.coc.y, 1e-3);
    CHECK_NEAR(m.constants.dof.depth_blur.y, 100.0f * cm.constants.dof.depth_blur.y, 1e-8);
    CHECK(m.out.max_background_coc_px == cm.out.max_background_coc_px);
    return 0;
}
