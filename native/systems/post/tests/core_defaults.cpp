// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Defaults against the engine's values (line references: Scene.cpp, 5.9.0), and
// that the defaults are inside the clamp ranges.
#include "core_test.hpp"

int main()
{
    ages_post_settings s;
    post_core_default_settings(&s);
    CHECK(s.size == sizeof(s) && s.version == AGES_POST_SETTINGS_VERSION && s.features == 0u);
    CHECK(s.exposure.method == AGES_POST_EXPOSURE_HISTOGRAM);          // 496
    CHECK(s.exposure.low_percent == 10.0f && s.exposure.high_percent == 90.0f); // 497-498
    CHECK(s.exposure.min_ev100 == -10.0f && s.exposure.max_ev100 == 20.0f);     // 505-506
    CHECK(s.exposure.speed_up == 3.0f && s.exposure.speed_down == 1.0f);        // 522-523
    CHECK(s.exposure.shutter_speed == 60.0f && s.exposure.iso == 100.0f);       // 492-493
    CHECK(s.local_exposure.highlight_contrast == 1.0f);                // 529
    CHECK(s.local_exposure.blurred_luminance_blend == 0.6f);           // 532
    CHECK(s.local_exposure.blurred_luminance_kernel_percent == 50.0f); // 533
    CHECK(s.depth_of_field.focal_distance_m == 0.0f);                  // 608
    CHECK(s.depth_of_field.fstop == 4.0f && s.depth_of_field.min_fstop == 1.2f); // 609-610
    CHECK(s.depth_of_field.blade_count == 5);                          // Scene.h 2707
    CHECK(s.depth_of_field.sensor_width_mm == 24.576f);                // 613
    CHECK(s.bloom.prefilter_min == 7.0f && s.bloom.prefilter_max == 15000.0f);   // 482-483
    CHECK(s.bloom.prefilter_mult == 15.0f && s.bloom.buffer_scale == 0.133f);    // 484-485
    CHECK(s.flares.bokeh_size_percent == 3.0f && s.flares.threshold == 8.0f);    // 541-542
    CHECK(s.flares.ghost_tints[3] == 0.6f && s.flares.ghost_tints[31] == 0.15f); // 639-646

    ages_post_settings before = s;
    CHECK(post_core_clamp_settings(&s) == 0u);
    CHECK(memcmp(&s, &before, sizeof(s)) == 0);

    s.depth_of_field.fstop = 0.5f;
    CHECK(post_core_clamp_settings(&s) == AGES_POST_FEATURE_DEPTH_OF_FIELD);
    CHECK(s.depth_of_field.fstop == 1.0f);
    return 0;
}
