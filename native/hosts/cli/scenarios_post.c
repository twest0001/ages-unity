/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* The post system as a host drives it: two views, a brightness that swings so
 * the adapted exposure changes, camera cuts, resizes and depth of field turning
 * on and off. The GPU exposure readback is stood in for by a function of the
 * frame number. Everything the library returns is folded into the trace; the
 * dirty bits that only say "prepare the bokeh or bloom kernel again" are masked,
 * because a hot swap sets them once. */
#include <math.h>
#include <string.h>

#include "ages/ages_post.h"
#include "scenarios.h"

#define TRY(call)                    \
    do {                             \
        const ages_result r_ = call; \
        if (r_ < 0) return r_;       \
    } while (0)

typedef struct post_host {
    ages_post_view main_view, small_view;
} post_host;

static ages_result build(ages_cli_env* env, ages_post_view view, uint32_t width, uint32_t height)
{
    const ages_post_api* api = (const ages_post_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const uint32_t f = env->frame;

    ages_post_settings settings;
    memset(&settings, 0, sizeof(settings));
    settings.size = sizeof(settings);
    settings.version = AGES_POST_SETTINGS_VERSION;
    TRY(api->default_settings(ctx, &settings));
    settings.features = AGES_POST_FEATURE_EXPOSURE | AGES_POST_FEATURE_LOCAL_EXPOSURE |
                        AGES_POST_FEATURE_CONVOLUTION_BLOOM | AGES_POST_FEATURE_LENS_FLARES;
    if ((f / 90u) % 2u == 0u) settings.features |= AGES_POST_FEATURE_DEPTH_OF_FIELD;
    settings.depth_of_field.focal_distance_m = 2.0f + (float)(f % 60u) * 0.1f;
    settings.local_exposure.highlight_contrast = 0.8f;

    ages_post_frame_input input;
    memset(&input, 0, sizeof(input));
    input.size = sizeof(input);
    input.version = AGES_POST_FRAME_INPUT_VERSION;
    input.view_width = input.buffer_width = width;
    input.view_height = input.buffer_height = height;
    input.horizontal_fov = 1.2f;
    input.depth_params[0] = 1.0f;
    input.delta_time = 1.0f / 60.0f;
    input.frame_index = f;
    input.flags = f % 250u == 0u ? AGES_POST_FRAME_CAMERA_CUT : 0u;
    input.last_exposure = f == 0u ? 0.0f : 0.5f + 0.25f * (float)((f / 30u) % 4u);

    ages_post_frame_output out;
    memset(&out, 0, sizeof(out));
    out.size = sizeof(out);
    out.version = AGES_POST_FRAME_OUTPUT_VERSION;
    ages_post_gpu_constants constants;
    TRY(api->build_frame(ctx, view, &input, &settings, &out, &constants));
    out.dirty &= ~(AGES_POST_DIRTY_BOKEH_LUT | AGES_POST_DIRTY_BLOOM_KERNEL);
    ages_cli_trace(env, &out, sizeof(out));
    ages_cli_trace(env, &constants, sizeof(constants));
    return AGES_OK;
}

static ages_result setup(ages_cli_env* env, void* state)
{
    post_host* h = (post_host*)state;
    const ages_post_api* api = (const ages_post_api*)env->system.api;
    ages_post_view_desc desc;
    memset(&desc, 0, sizeof(desc));
    desc.size = sizeof(desc);
    desc.version = AGES_POST_VIEW_DESC_VERSION;
    TRY(api->view_create(env->system.ctx, &desc, &h->main_view));
    TRY(api->view_create(env->system.ctx, &desc, &h->small_view));
    return AGES_OK;
}

static ages_result frame_step(ages_cli_env* env, void* state)
{
    post_host* h = (post_host*)state;
    const uint32_t wide = (env->frame / 200u) % 2u == 0u;
    TRY(build(env, h->main_view, wide ? 1920u : 1280u, wide ? 1080u : 720u));
    if (env->frame % 4u == 0u) TRY(build(env, h->small_view, 320u, 180u));
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_post = {
    "post", 0, sizeof(post_host), 0, setup, frame_step, 0,
};
