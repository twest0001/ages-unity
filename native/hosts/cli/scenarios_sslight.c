/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Screen-space lighting as a host drives it: a camera flight with cuts and
 * resizes, two views, four shadow lights, changing settings and subsurface
 * profiles. Every output is folded into the trace, except the profile upload
 * counter and its dirty bit: a hot swap rebuilds the table once, by design.
 *
 * There is no golden value yet; `swaptest sslight v1 v1` compares the run with
 * and without swaps. */
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ages/ages_sslight.h"
#include "scenarios.h"

#define TRY(call)                    \
    do {                             \
        const ages_result r_ = call; \
        if (r_ < 0) return r_;       \
    } while (0)

typedef struct sslight_host {
    ages_sslight_view main_view, small_view;
    ages_sslight_profile skin, wax;
} sslight_host;

/* Scene (forward, right, up) -> host axes. */
static ages_vec3 scene_dir(const ages_space* s, double forward, double right, double up)
{
    ages_vec3 v;
    v.x = (float)(forward * s->forward.x + right * s->right.x + up * s->up.x);
    v.y = (float)(forward * s->forward.y + right * s->right.y + up * s->up.y);
    v.z = (float)(forward * s->forward.z + right * s->right.z + up * s->up.z);
    return v;
}

static ages_result setup(ages_cli_env* env, void* state)
{
    sslight_host* h = (sslight_host*)state;
    const ages_sslight_api* api = (const ages_sslight_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;

    ages_sslight_view_desc vd;
    memset(&vd, 0, sizeof(vd));
    vd.size = sizeof(vd);
    vd.version = AGES_SSLIGHT_VIEW_DESC_VERSION;
    vd.user = 1u;
    TRY(api->view_create(ctx, &vd, &h->main_view));
    vd.user = 2u;
    TRY(api->view_create(ctx, &vd, &h->small_view));

    ages_sslight_profile_desc pd;
    memset(&pd, 0, sizeof(pd));
    pd.size = sizeof(pd);
    pd.version = AGES_SSLIGHT_PROFILE_VERSION;
    TRY(api->default_profile(ctx, &pd));
    TRY(api->profile_create(ctx, &pd, &h->skin));
    pd.surface_albedo.y = 0.8f;
    pd.world_unit_scale = 0.4f;
    TRY(api->profile_create(ctx, &pd, &h->wax));
    return AGES_OK;
}

/* What a game would change while running. */
static ages_result edit(ages_cli_env* env, sslight_host* h)
{
    const ages_sslight_api* api = (const ages_sslight_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const uint32_t frame = env->frame;

    if (frame % 120u == 0u) {
        ages_sslight_settings s;
        memset(&s, 0, sizeof(s));
        s.size = sizeof(s);
        s.version = AGES_SSLIGHT_SETTINGS_VERSION;
        TRY(api->default_settings(ctx, (int32_t)((frame / 120u) % 4u), &s));
        s.effects = (frame / 120u) % 5u == 4u ? AGES_SSLIGHT_EFFECT_AO : 15u;
        if ((frame / 240u) % 2u) s.shadow_flags = AGES_SSLIGHT_SHADOW_LENGTH_IN_WORLD;
        TRY(api->set_settings(ctx, h->main_view, &s));
    }
    if (frame % 90u == 45u) {
        ages_sslight_profile_desc pd;
        memset(&pd, 0, sizeof(pd));
        pd.size = sizeof(pd);
        pd.version = AGES_SSLIGHT_PROFILE_VERSION;
        TRY(api->default_profile(ctx, &pd));
        pd.mean_free_path_distance_cm = 0.5f + (float)((frame / 90u) % 6u);
        TRY(api->profile_update(ctx, h->wax, &pd));
    }
    return AGES_OK;
}

static ages_result build(ages_cli_env* env, ages_sslight_view view, uint32_t width, uint32_t height)
{
    const ages_sslight_api* api = (const ages_sslight_api*)env->system.api;
    const ages_space* space = env->space;
    const uint32_t frame = env->frame;
    const double metre = 1.0 / (double)space->meters_per_unit;

    ages_sslight_frame_input in;
    memset(&in, 0, sizeof(in));
    in.size = sizeof(in);
    in.version = AGES_SSLIGHT_FRAME_INPUT_VERSION;
    in.camera_position[0] = metre * 3.0 * (double)frame * space->forward.x;
    in.camera_position[1] = metre * 3.0 * (double)frame * space->forward.y;
    in.camera_position[2] = metre * 3.0 * (double)frame * space->forward.z;

    /* Look ahead, sweeping left and right. Rows: right, up, forward. */
    const double yaw = 0.6 * sin(0.008 * (double)frame);
    const ages_vec3 f = scene_dir(space, cos(yaw), sin(yaw), 0.0);
    const ages_vec3 r = scene_dir(space, -sin(yaw), cos(yaw), 0.0);
    const ages_vec3 u = scene_dir(space, 0.0, 0.0, 1.0);
    const ages_vec3 rows[3] = {r, u, f};
    for (int row = 0; row < 3; ++row) {
        in.camera_relative_to_view[0 * 4 + row] = rows[row].x;
        in.camera_relative_to_view[1 * 4 + row] = rows[row].y;
        in.camera_relative_to_view[2 * 4 + row] = rows[row].z;
    }
    in.camera_relative_to_view[15] = 1.0f;

    const float sy = 1.7320508f;
    in.view_to_clip[0] = sy * (float)height / (float)width;
    in.view_to_clip[5] = sy;
    in.view_to_clip[11] = 1.0f;
    in.view_to_clip[14] = (float)(0.1 * metre);
    in.clip_flags = AGES_SSLIGHT_CLIP_DEPTH_ZERO_TO_ONE | AGES_SSLIGHT_CLIP_REVERSED_Z | AGES_SSLIGHT_CLIP_UV_Y_DOWN;
    in.jitter_pixels.x = (float)(frame % 8u) / 8.0f - 0.4375f;
    in.jitter_pixels.y = (float)(frame % 3u) / 3.0f - 0.3333f;
    in.viewport_width = in.buffer_width = width;
    in.viewport_height = in.buffer_height = height;
    in.frame_index = frame;
    if (frame % 250u == 125u) in.flags = AGES_SSLIGHT_FRAME_CAMERA_CUT;
    in.delta_time = 1.0f / 60.0f;
    in.pre_exposure = 1.0f + 0.5f * (float)sin(0.02 * (double)frame);

    in.light_count = frame % 100u < 80u ? 4u : 1u;
    for (uint32_t i = 0; i < in.light_count; ++i) {
        ages_sslight_shadow_light* l = &in.lights[i];
        l->kind = i < 2u ? AGES_SSLIGHT_LIGHT_DIRECTIONAL : AGES_SSLIGHT_LIGHT_POSITIONAL;
        const double a = 0.01 * (double)frame + 1.7 * (double)i;
        l->vector = i < 2u ? scene_dir(space, 0.6 * cos(a), 0.6 * sin(a), 0.8)
                           : scene_dir(space, metre * (4.0 + cos(a)), metre * sin(a), metre * 1.5);
        l->intensity = 1.0f;
    }

    ages_sslight_frame_output out;
    memset(&out, 0, sizeof(out));
    out.size = sizeof(out);
    out.version = AGES_SSLIGHT_FRAME_OUTPUT_VERSION;
    ages_sslight_gpu_constants constants;
    TRY(api->build_frame(env->system.ctx, view, &in, &out, &constants));
    out.dirty &= ~(uint32_t)AGES_SSLIGHT_DIRTY_PROFILES;
    out.profile_version = 0u;
    ages_cli_trace(env, &out, sizeof(out));
    ages_cli_trace(env, &constants, sizeof(constants));
    return AGES_OK;
}

static ages_result frame_step(ages_cli_env* env, void* state)
{
    sslight_host* h = (sslight_host*)state;
    const ages_sslight_api* api = (const ages_sslight_api*)env->system.api;

    TRY(edit(env, h));
    /* The main view resizes now and then. */
    const int low_res = (env->frame / 300u) % 2u == 1u;
    TRY(build(env, h->main_view, low_res ? 1280u : 1920u, low_res ? 720u : 1080u));
    if (env->frame % 4u == 0u) TRY(build(env, h->small_view, 257u, 255u));

    if (env->frame % 64u == 0u) {
        float table[3 * AGES_SSLIGHT_PROFILE_ROW_TEXELS * 4];
        uint32_t rows = 0u;
        memset(table, 0, sizeof(table));
        TRY(api->profile_table(env->system.ctx, table, sizeof(table) / sizeof(table[0]), &rows));
        ages_cli_trace(env, table, sizeof(table));
    }
    if (env->frame == 599u) printf("sslight: observation hash after frame 599: %016" PRIx64 "\n", env->trace);
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_sslight = {
    "sslight", 0, sizeof(sslight_host), 0, setup, frame_step, 0,
};
