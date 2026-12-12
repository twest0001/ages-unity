// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "core_test.hpp"

int main()
{
    CHECK_NEAR(post_core_camera_ev100(1.0f, 1.0f, 100.0f), 0.0, 1e-5);
    CHECK_NEAR(post_core_camera_ev100(4.0f, 60.0f, 100.0f), log2(960.0), 1e-4);
    CHECK_NEAR(post_core_camera_ev100(4.0f, 60.0f, 200.0f), log2(960.0) - 1.0, 1e-4);

    Frame f;
    f.settings.features = AGES_POST_FEATURE_EXPOSURE;
    f.settings.exposure.method = AGES_POST_EXPOSURE_MANUAL;
    f.settings.exposure.apply_physical_camera = 0u;
    f.run();
    CHECK_NEAR(f.out.exposure, 2.0, 1e-5); // default bias is +1 stop
    CHECK(f.out.passes == AGES_POST_PASS_APPLY_EXPOSURE);

    f.settings.exposure.apply_physical_camera = 1u;
    f.run();
    CHECK_NEAR(f.out.exposure, 2.0 / 960.0, 1e-7);

    f.settings.exposure.method = AGES_POST_EXPOSURE_HISTOGRAM;
    f.input.last_exposure = 0.25f;
    f.run();
    CHECK(f.out.exposure == 0.25f);
    CHECK((f.out.passes & AGES_POST_PASS_HISTOGRAM) != 0u);
    CHECK(f.out.sizes.histogram_buckets == AGES_POST_HISTOGRAM_BUCKETS);
    f.input.last_exposure = 0.0f; // no readback this frame: keep the last known
    f.run();
    CHECK(f.out.exposure == 0.25f);
    return 0;
}
