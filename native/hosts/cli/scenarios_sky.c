/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* The sky as a host drives it: a day cycle over a camera flight from the ground
 * into the cloud layer, with a second light, moving local fog volumes, camera
 * cuts, parameter and quality changes and a reflection view. Everything the
 * library returns is folded into the trace; the dirty bits that only say
 * "rebuild the look-up tables" are masked, because a hot swap sets them once.
 *
 * `ages_host_cli run sky --frames 600` prints the hash after frame 599 and, on
 * Linux x86-64, fails if it differs from the golden value below. */
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ages/ages_sky.h"
#include "scenarios.h"

/* Updated for the cloud noise index: accumulating cloud modes pass the whole 64-step
 * index in render.z (db69f618, 22ce7bb4); with the old index the hash is still
 * d1ad47fb1b11ab2d, the value before. */
#define SKY_GOLDEN 0x531cb76070ac3c1dull
#define SKY_GOLDEN_FRAME 599u
#define SKY_VOLUMES 40
#define SKY_PI 3.14159265358979323846

#define TRY(call)                    \
    do {                             \
        const ages_result r_ = call; \
        if (r_ < 0) return r_;       \
    } while (0)

typedef struct sky_host {
    ages_sky sky;
    ages_sky_view main_view, reflection_view;
    ages_sky_fog_volume volumes[SKY_VOLUMES];
} sky_host;

/* Scene (forward, right, up) -> host axes. */
static ages_vec3 scene_dir(const ages_space* s, double forward, double right, double up)
{
    ages_vec3 v;
    v.x = (float)(forward * s->forward.x + right * s->right.x + up * s->up.x);
    v.y = (float)(forward * s->forward.y + right * s->right.y + up * s->up.y);
    v.z = (float)(forward * s->forward.z + right * s->right.z + up * s->up.z);
    return v;
}

/* Scene metres -> host units. */
static void scene_point(const ages_space* s, double forward, double right, double up, double out[3])
{
    const double k = 1.0 / (double)s->meters_per_unit;
    out[0] = (forward * s->forward.x + right * s->right.x + up * s->up.x) * k;
    out[1] = (forward * s->forward.y + right * s->right.y + up * s->up.y) * k;
    out[2] = (forward * s->forward.z + right * s->right.z + up * s->up.z) * k;
}

/* The camera's place in scene metres; a cut jumps to another track. */
static void flight(uint32_t frame, double out[3])
{
    const double f = (double)frame;
    const uint32_t track = (frame + 125u) / 250u;
    out[0] = 3.0 * f + 4000.0 * (double)(track % 3u);
    out[1] = 150.0 * sin(0.011 * f) + 900.0 * (double)(track % 2u);
    out[2] = 2.0 + 4000.0 * (1.0 - cos(0.0105 * f));
}

static ages_sky_fog_volume_desc volume_desc(const ages_space* space, const ages_sky_fog_volume_desc* base, uint32_t i,
                                            uint32_t frame)
{
    ages_sky_fog_volume_desc d = *base;
    double p[3];
    const double angle = 0.013 * (double)frame + (double)i;
    scene_point(space, 45.0 * (double)i + 20.0 * sin(angle), 30.0 * cos(angle) - 15.0, 1.0 + (double)(i % 4u), p);
    d.transform.pos.x = (float)p[0];
    d.transform.pos.y = (float)p[1];
    d.transform.pos.z = (float)p[2];
    d.transform.rot.x = 0.2f;
    d.transform.rot.y = (float)(0.1 * (double)(i % 5u));
    d.transform.rot.z = (float)sin(0.5 * angle);
    d.transform.rot.w = 1.0f;
    d.transform.scale.x = d.transform.scale.y = d.transform.scale.z = 0.5f + 0.25f * (float)(i % 6u);
    d.radial_density = 0.25f + 0.05f * (float)(i % 7u);
    d.phase_g = 0.1f * (float)(i % 8u);
    d.sort_priority = (int32_t)(i % 3u) - 1;
    return d;
}

static ages_result setup(ages_cli_env* env, void* state)
{
    sky_host* h = (sky_host*)state;
    const ages_sky_api* api = (const ages_sky_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;

    ages_sky_desc sd;
    memset(&sd, 0, sizeof(sd));
    sd.size = sizeof(sd);
    sd.version = AGES_SKY_DESC_VERSION;
    sd.quality_preset = AGES_SKY_PRESET_DESKTOP;
    sd.user = 0x534B59u;
    TRY(api->sky_create(ctx, &sd, &h->sky));

    ages_sky_view_desc vd;
    memset(&vd, 0, sizeof(vd));
    vd.size = sizeof(vd);
    vd.version = AGES_SKY_VIEW_DESC_VERSION;
    vd.kind = AGES_SKY_VIEW_MAIN;
    TRY(api->view_create(ctx, h->sky, &vd, &h->main_view));
    vd.kind = AGES_SKY_VIEW_REFLECTION;
    TRY(api->view_create(ctx, h->sky, &vd, &h->reflection_view));

    ages_sky_fog_volume_desc base;
    TRY(api->default_fog_volume(ctx, &base));
    for (uint32_t i = 0; i < SKY_VOLUMES; ++i) {
        const ages_sky_fog_volume_desc d = volume_desc(env->space, &base, i, 0);
        TRY(api->fog_volume_create(ctx, h->sky, &d, &h->volumes[i]));
    }
    return AGES_OK;
}

/* What a game would change while running. */
static ages_result edit(ages_cli_env* env, sky_host* h)
{
    const ages_sky_api* api = (const ages_sky_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const uint32_t frame = env->frame;
    const double day = (double)(frame % 600u) / 600.0;

    ages_sky_light lights[2];
    TRY(api->default_light(ctx, &lights[0]));
    lights[1] = lights[0];
    const double elevation = 60.0 * sin(2.0 * SKY_PI * day) * SKY_PI / 180.0;
    const double azimuth = 2.0 * SKY_PI * day;
    lights[0].direction_to_light = scene_dir(env->space, cos(elevation) * cos(azimuth), cos(elevation) * sin(azimuth),
                                             sin(elevation));
    lights[1].direction_to_light =
        scene_dir(env->space, -cos(elevation) * cos(azimuth), -cos(elevation) * sin(azimuth), 0.4);
    lights[1].illuminance_lux = 0.25f;
    lights[1].color.r = 0.6f;
    lights[1].flags = AGES_SKY_LIGHT_ENABLED;
    TRY(api->set_lights(ctx, h->sky, lights, frame % 120u < 90u ? 2u : 1u));

    if (frame % 30u == 0) {
        ages_sky_height_fog fog;
        fog.size = sizeof(fog);
        fog.version = AGES_SKY_HEIGHT_FOG_VERSION;
        TRY(api->get_height_fog(ctx, h->sky, &fog));
        fog.density_per_m = 0.001f + 0.0005f * (float)((frame / 30u) % 8u);
        fog.second_density_per_m = (frame / 30u) % 3u == 0 ? 0.001f : 0.0f;
        TRY(api->set_height_fog(ctx, h->sky, &fog));
    }
    if (frame % 400u == 200u) {
        ages_sky_atmosphere atmosphere;
        atmosphere.size = sizeof(atmosphere);
        atmosphere.version = AGES_SKY_ATMOSPHERE_VERSION;
        TRY(api->get_atmosphere(ctx, h->sky, &atmosphere));
        atmosphere.mie_scattering_scale_per_km = 0.003996f * (float)(1u + (frame / 400u) % 3u);
        TRY(api->set_atmosphere(ctx, h->sky, &atmosphere));
    }
    if (frame % 200u == 0) {
        ages_sky_clouds clouds;
        clouds.size = sizeof(clouds);
        clouds.version = AGES_SKY_CLOUDS_VERSION;
        TRY(api->get_clouds(ctx, h->sky, &clouds));
        clouds.model.wind_velocity_m_per_s = scene_dir(env->space, 10.0 + (double)((frame / 200u) % 4u) * 5.0, 3.0, 0.0);
        clouds.model.seed = frame / 600u;
        TRY(api->set_clouds(ctx, h->sky, &clouds));
    }
    if (frame % 500u == 250u || frame % 500u == 400u) {
        ages_sky_quality quality;
        quality.size = sizeof(quality);
        quality.version = AGES_SKY_QUALITY_VERSION;
        TRY(api->quality_preset(ctx, frame % 500u == 250u ? AGES_SKY_PRESET_LOW_END : AGES_SKY_PRESET_DESKTOP, &quality));
        TRY(api->set_quality(ctx, h->sky, &quality));
    }

    ages_sky_fog_volume_desc base;
    TRY(api->default_fog_volume(ctx, &base));
    if (frame % 90u == 45u) {
        const uint32_t i = (frame / 90u) % SKY_VOLUMES;
        const ages_sky_fog_volume_desc d = volume_desc(env->space, &base, i, frame);
        TRY(api->fog_volume_destroy(ctx, h->sky, h->volumes[i]));
        TRY(api->fog_volume_create(ctx, h->sky, &d, &h->volumes[i]));
    }
    if (frame % 7u == 0) {
        ages_sky_fog_volume_desc descs[SKY_VOLUMES];
        for (uint32_t i = 0; i < SKY_VOLUMES; ++i) descs[i] = volume_desc(env->space, &base, i, frame);
        TRY(api->fog_volumes_update(ctx, h->sky, h->volumes, descs, SKY_VOLUMES));
    }
    return AGES_OK;
}

static ages_result build(ages_cli_env* env, sky_host* h, ages_sky_view view, uint32_t width, uint32_t height)
{
    const ages_sky_api* api = (const ages_sky_api*)env->system.api;
    const ages_space* space = env->space;
    const uint32_t frame = env->frame;

    ages_sky_frame_input in;
    memset(&in, 0, sizeof(in));
    in.size = sizeof(in);
    in.version = AGES_SKY_FRAME_INPUT_VERSION;
    double p[3];
    flight(frame, p);
    scene_point(space, p[0], p[1], p[2], in.camera_position);

    /* Look ahead, sweeping left and right and nodding. */
    const double yaw = 0.6 * sin(0.008 * (double)frame), pitch = 0.25 * sin(0.017 * (double)frame);
    const ages_vec3 f = scene_dir(space, cos(pitch) * cos(yaw), cos(pitch) * sin(yaw), sin(pitch));
    const ages_vec3 r = scene_dir(space, -sin(yaw), cos(yaw), 0.0);
    const ages_vec3 u = scene_dir(space, -sin(pitch) * cos(yaw), -sin(pitch) * sin(yaw), cos(pitch));
    in.camera_forward = f;
    in.clip_flags = AGES_SKY_CLIP_DEPTH_ZERO_TO_ONE | AGES_SKY_CLIP_REVERSED_Z | AGES_SKY_CLIP_UV_Y_DOWN;
    in.near_plane = 0.1f / space->meters_per_unit;
    const float sy = 1.7320508f, sx = sy * (float)height / (float)width;
    const float rows[4][4] = {{sx * r.x, sx * r.y, sx * r.z, 0.0f},
                              {sy * u.x, sy * u.y, sy * u.z, 0.0f},
                              {0.0f, 0.0f, 0.0f, in.near_plane},
                              {f.x, f.y, f.z, 0.0f}};
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col) in.camera_relative_to_clip[col * 4 + row] = rows[row][col];
    in.jitter_pixels.x = (float)(frame % 8u) / 8.0f - 0.4375f;
    in.jitter_pixels.y = (float)(frame % 3u) / 3.0f - 0.3333f;
    in.viewport_width = width;
    in.viewport_height = height;
    in.buffer_width = width;
    in.buffer_height = height;
    in.frame_index = frame;
    in.flags = AGES_SKY_FRAME_FOG_SHOW;
    if (frame % 250u == 125u) in.flags |= AGES_SKY_FRAME_CAMERA_CUT;
    in.delta_time = 1.0f / 60.0f;
    in.pre_exposure = 1.0f + 0.5f * (float)sin(0.02 * (double)frame);

    ages_sky_frame_output out;
    memset(&out, 0, sizeof(out));
    out.size = sizeof(out);
    out.version = AGES_SKY_FRAME_OUTPUT_VERSION;
    ages_sky_gpu_constants constants;
    ages_sky_gpu_fog_volume records[AGES_SKY_MAX_FOG_VOLUMES_PER_VIEW];
    const ages_view records_view = {records, AGES_SKY_MAX_FOG_VOLUMES_PER_VIEW, sizeof(records[0]), 0};
    TRY(api->build_frame(env->system.ctx, h->sky, view, &in, &out, &constants, &records_view));

    out.dirty &= ~(uint32_t)(AGES_SKY_DIRTY_TRANSMITTANCE_LUT | AGES_SKY_DIRTY_MULTI_SCATTERING |
                             AGES_SKY_DIRTY_DISTANT_SKY_LIGHT);
    ages_cli_trace(env, &out, sizeof(out));
    ages_cli_trace(env, &constants, sizeof(constants));
    ages_cli_trace(env, records, (uint64_t)out.fog_volume_count * sizeof(records[0]));
    return AGES_OK;
}

static ages_result frame_step(ages_cli_env* env, void* state)
{
    sky_host* h = (sky_host*)state;
    const ages_sky_api* api = (const ages_sky_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;

    TRY(edit(env, h));
    TRY(build(env, h, h->main_view, 1920, 1080));
    if (env->frame % 4u == 0) TRY(build(env, h, h->reflection_view, 256, 256));

    if (env->frame % 16u == 0) {
        ages_sky_light_result results[2];
        memset(results, 0, sizeof(results));
        TRY(api->lights_evaluate(ctx, h->sky, results, 2));
        ages_cli_trace(env, results, sizeof(results));
        const ages_vec3 directions[3] = {scene_dir(env->space, 0.0, 0.0, 1.0), scene_dir(env->space, 1.0, 0.0, 0.0),
                                         scene_dir(env->space, 0.6, 0.0, -0.8)};
        ages_sky_rgb transmittance[3];
        TRY(api->light_transmittance(ctx, h->sky, directions, transmittance, 3));
        ages_cli_trace(env, transmittance, sizeof(transmittance));
        ages_sky_info info;
        memset(&info, 0, sizeof(info));
        info.size = sizeof(info);
        info.version = AGES_SKY_INFO_VERSION;
        TRY(api->sky_info(ctx, h->sky, &info));
        ages_cli_trace(env, &info, sizeof(info));
    }

    if (env->frame == SKY_GOLDEN_FRAME) {
        printf("sky: observation hash after frame %u: %016" PRIx64 " (golden %016" PRIx64 ")\n", env->frame, env->trace,
               (uint64_t)SKY_GOLDEN);
#if defined(__linux__) && defined(__x86_64__)
        /* Other platforms' maths libraries may differ in the last bit. */
        if (env->trace != SKY_GOLDEN) return AGES_ERR_STATE;
#endif
    }
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_sky = {
    "sky", 0, sizeof(sky_host), 0, setup, frame_step, 0,
};
