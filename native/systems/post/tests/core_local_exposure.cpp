// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "core_test.hpp"

int main()
{
    Frame f;
    for (float ev = -4.0f; ev <= 20.0f; ev += 1.0f)
        CHECK_NEAR(post_core_local_exposure_gain(&f.settings, ev), 1.0, 1e-5);

    f.settings.local_exposure.highlight_contrast = 0.5f;
    CHECK(post_core_local_exposure_gain(&f.settings, 16.0f) < 1.0f);
    CHECK_NEAR(post_core_local_exposure_gain(&f.settings, 2.0f), 1.0, 1e-5);

    f.settings.local_exposure.highlight_contrast = 1.0f;
    f.settings.local_exposure.shadow_contrast = 0.5f;
    CHECK(post_core_local_exposure_gain(&f.settings, 2.0f) > 1.0f);
    CHECK_NEAR(post_core_local_exposure_gain(&f.settings, 16.0f), 1.0, 1e-5);

    f.settings.features = AGES_POST_FEATURE_LOCAL_EXPOSURE;
    f.run();
    CHECK(f.out.passes == (AGES_POST_PASS_LOCAL_EXPOSURE | AGES_POST_PASS_APPLY_EXPOSURE));
    f.settings.local_exposure.shadow_contrast = 1.0f; // nothing to do
    f.run();
    CHECK(f.out.passes == 0u);
    return 0;
}
