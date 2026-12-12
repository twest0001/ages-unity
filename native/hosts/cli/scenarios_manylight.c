/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Many lights the way an engine drives them: a few hundred lights, some moving,
 * some destroyed and created again, one flying camera. Everything build_frame
 * returns goes into the trace.
 *
 * The scene uses the CLI's space: metres, Z up, right = -Y. */
#include <math.h>
#include <string.h>

#include "ages/ages_manylight.h"
#include "scenarios.h"

#define LIGHTS 400

typedef struct scene {
    ages_manylight_scene scene;
    ages_manylight_view view;
    ages_manylight_light lights[LIGHTS];
    uint64_t random;
    /* Per-frame outputs, rewritten every frame. */
    ages_manylight_gpu_light records[LIGHTS];
    uint32_t prev[LIGHTS];
    float ratio[LIGHTS];
} scene;

#define CALL(x)                      \
    do {                             \
        const ages_result r_ = (x);  \
        if (r_ < 0) return r_;       \
    } while (0)

static float next_range(scene* s, float a, float b)
{
    s->random = s->random * 6364136223846793005ull + 1442695040888963407ull;
    return a + (b - a) * (float)((s->random >> 40) & 0xFFFFu) / 65536.0f;
}

static ages_manylight_light_desc make_light(scene* s, const ages_manylight_light_desc* base, uint32_t i)
{
    ages_manylight_light_desc d = *base;
    d.type = (int32_t)(i % 3u);
    d.position.x = next_range(s, -10.0f, 60.0f);
    d.position.y = next_range(s, -25.0f, 25.0f);
    d.position.z = next_range(s, 0.5f, 6.0f);
    d.range = next_range(s, 2.0f, 8.0f);
    d.color.x = next_range(s, 0.2f, 1.0f);
    d.color.y = next_range(s, 0.2f, 1.0f);
    d.color.z = next_range(s, 0.2f, 1.0f);
    d.intensity = next_range(s, 10.0f, 200.0f);
    d.direction.x = 0.0f;
    d.direction.y = 0.0f;
    d.direction.z = -1.0f;
    d.tangent.x = 1.0f;
    d.tangent.y = 0.0f;
    d.tangent.z = 0.0f;
    return d;
}

static ages_result default_desc(const ages_manylight_api* api, ages_plugin_ctx* ctx, ages_manylight_light_desc* d)
{
    memset(d, 0, sizeof *d);
    d->size = sizeof *d;
    d->version = 1;
    return api->default_light(ctx, AGES_MANYLIGHT_TYPE_POINT, d);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    scene* s = (scene*)state;
    const ages_manylight_api* api = (const ages_manylight_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    s->random = 0x5eed;
    ages_manylight_scene_desc sd;
    memset(&sd, 0, sizeof sd);
    sd.size = sizeof sd;
    sd.version = 1;
    CALL(api->scene_create(ctx, &sd, &s->scene));
    CALL(api->view_create(ctx, s->scene, &s->view));
    ages_manylight_light_desc base;
    CALL(default_desc(api, ctx, &base));
    for (uint32_t i = 0; i < LIGHTS; ++i) {
        const ages_manylight_light_desc d = make_light(s, &base, i);
        CALL(api->light_create(ctx, s->scene, &d, &s->lights[i]));
    }
    return AGES_OK;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    scene* s = (scene*)state;
    const ages_manylight_api* api = (const ages_manylight_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const uint32_t f = env->frame;

    ages_manylight_light_desc base;
    CALL(default_desc(api, ctx, &base));
    for (uint32_t k = 0; k < 16; ++k) { /* move */
        const uint32_t i = (f * 7u + k * 23u) % LIGHTS;
        const ages_manylight_light_desc d = make_light(s, &base, i);
        CALL(api->lights_update(ctx, s->scene, &s->lights[i], &d, 1));
    }
    if (f % 5u == 0) { /* replace */
        const uint32_t i = (f * 13u) % LIGHTS;
        CALL(api->light_destroy(ctx, s->scene, s->lights[i]));
        const ages_manylight_light_desc d = make_light(s, &base, i);
        CALL(api->light_create(ctx, s->scene, &d, &s->lights[i]));
    }

    ages_manylight_frame_input in;
    memset(&in, 0, sizeof in);
    in.size = sizeof in;
    in.version = 1;
    in.camera_position[0] = (double)(f % 600u) * 0.05;
    in.camera_position[2] = 2.0;
    in.camera_forward.x = 1.0f;
    in.camera_right.y = -1.0f;
    in.camera_up.z = 1.0f;
    in.near_plane = 0.1f;
    in.far_plane = 200.0f;
    in.tan_half_fov_x = 1.0264004f;
    in.tan_half_fov_y = 0.5773503f;
    /* Reversed-Z infinite projection, column-major: rows right, up, near, forward. */
    in.world_cr_to_clip[1 * 4 + 0] = -1.0f / in.tan_half_fov_x;
    in.world_cr_to_clip[2 * 4 + 1] = 1.0f / in.tan_half_fov_y;
    in.world_cr_to_clip[3 * 4 + 2] = in.near_plane;
    in.world_cr_to_clip[0 * 4 + 3] = 1.0f;
    in.view_width = 1920;
    in.view_height = 1080;
    in.flags = AGES_MANYLIGHT_CLIP_DEPTH_ZERO_TO_ONE | AGES_MANYLIGHT_CLIP_REVERSED_Z | AGES_MANYLIGHT_CLIP_UV_Y_DOWN;
    if (f % 250u == 249u) in.flags |= AGES_MANYLIGHT_FRAME_CAMERA_CUT;
    in.pre_exposure = 1.0f + 0.5f * (float)(f % 3u);

    ages_manylight_frame_output out;
    memset(&out, 0, sizeof out);
    out.size = sizeof out;
    out.version = 1;
    ages_manylight_gpu_constants constants;
    const ages_view records = {s->records, LIGHTS, sizeof s->records[0], 0};
    const ages_view prev = {s->prev, LIGHTS, sizeof s->prev[0], 0};
    const ages_view ratio = {s->ratio, LIGHTS, sizeof s->ratio[0], 0};
    CALL(api->build_frame(ctx, s->scene, s->view, &in, &out, &constants, &records, &prev, &ratio));

    ages_cli_trace(env, &out, sizeof out);
    ages_cli_trace(env, &constants, sizeof constants);
    ages_cli_trace(env, s->records, (uint64_t)out.light_count * sizeof s->records[0]);
    ages_cli_trace(env, s->prev, (uint64_t)out.light_count * sizeof s->prev[0]);
    ages_cli_trace(env, s->ratio, (uint64_t)out.light_count * sizeof s->ratio[0]);
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_manylight = {
    "manylight", 0, sizeof(scene), 0, setup, frame, 0,
};
