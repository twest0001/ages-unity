// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared helpers of the post core tests.
#ifndef AGES_POST_CORE_TEST_HPP
#define AGES_POST_CORE_TEST_HPP

#include <math.h>
#include <string.h>

#include "post/post_core.h"
#include "tests/test_support.hpp"

#define CHECK_NEAR(a, b, tol) CHECK(fabs(static_cast<double>(a) - static_cast<double>(b)) <= (tol))

// One 1920x1080, 90 degree view with default settings and the desktop preset.
struct Frame {
    ages_post_settings settings;
    ages_post_quality quality;
    ages_post_frame_input input;
    post_core_view view;
    ages_post_frame_output out;
    ages_post_gpu_constants constants;
    float meters_per_unit;

    Frame()
    {
        post_core_default_settings(&settings);
        post_core_quality_preset(AGES_POST_PRESET_DESKTOP, &quality);
        memset(&input, 0, sizeof(input));
        input.size = sizeof(input);
        input.version = AGES_POST_FRAME_INPUT_VERSION;
        input.view_width = input.buffer_width = 1920u;
        input.view_height = input.buffer_height = 1080u;
        input.horizontal_fov = 1.5707963f;
        input.delta_time = 1.0f / 60.0f;
        memset(&view, 0, sizeof(view));
        memset(&out, 0, sizeof(out));
        meters_per_unit = 1.0f;
    }
    void run()
    {
        post_core_frame_args args = {&input, &settings, &quality, meters_per_unit, 0u};
        post_core_frame(&args, &view, &out, &constants);
        ++input.frame_index;
    }
};

#endif
