/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Hair as a host drives it: one cooked patch of strands, two rigid instances
 * that move and turn, a moving sphere collider and gusting wind. Every guide
 * displacement is folded into the trace, so swaptest checks that a hot swap
 * changes nothing. */
#include <math.h>
#include <string.h>

#include "ages/ages_hair.h"
#include "scenarios.h"

#define HAIR_STRANDS 64u
#define HAIR_POINTS 8u
#define HAIR_INSTANCES 2u
#define HAIR_GUIDE_POINTS_MAX (HAIR_STRANDS * HAIR_POINTS)
#define HAIR_BLOB_MAX (1u << 18)

#define TRY(call)                    \
    do {                             \
        const ages_result r_ = call; \
        if (r_ < 0) return r_;       \
    } while (0)

typedef struct hair_host {
    uint64_t           blob_size;
    uint32_t           guide_points;
    uint32_t           _pad0;
    ages_hair_instance instances[HAIR_INSTANCES];
    ages_hair_gpu_guide_delta deltas[HAIR_INSTANCES][HAIR_GUIDE_POINTS_MAX];
    uint64_t           blob[HAIR_BLOB_MAX / 8u];
} hair_host;

static ages_result AGES_CALL hair_write(void* user, const void* data, uint64_t size)
{
    hair_host* h = (hair_host*)user;
    if (h->blob_size + size > HAIR_BLOB_MAX) return AGES_ERR_OUT_OF_MEMORY;
    memcpy((unsigned char*)h->blob + h->blob_size, data, size);
    h->blob_size += size;
    return AGES_OK;
}

/* Strands in a square patch, growing along the host's up axis, host units. */
static ages_result cook(ages_cli_env* env, hair_host* h, const ages_loader_binding* target)
{
    static ages_vec3 positions[HAIR_STRANDS * HAIR_POINTS];
    static uint32_t offsets[HAIR_STRANDS + 1u];
    const ages_hair_api* api = (const ages_hair_api*)target->api;
    const ages_space* s = env->space;
    const float unit = 1.0f / s->meters_per_unit;
    uint32_t i, k;
    ages_hair_groom_desc d;
    ages_hair_cook_settings settings;
    ages_writer w;

    for (i = 0u; i < HAIR_STRANDS; ++i) {
        const float x = 0.01f * (float)(i % 8u) * unit, y = 0.01f * (float)(i / 8u) * unit;
        offsets[i] = i * HAIR_POINTS;
        for (k = 0u; k < HAIR_POINTS; ++k) {
            const float z = 0.2f * (float)k / (float)(HAIR_POINTS - 1u) * unit;
            ages_vec3* p = &positions[i * HAIR_POINTS + k];
            p->x = x * s->forward.x + y * s->right.x + z * s->up.x;
            p->y = x * s->forward.y + y * s->right.y + z * s->up.y;
            p->z = x * s->forward.z + y * s->right.z + z * s->up.z;
        }
    }
    offsets[HAIR_STRANDS] = HAIR_STRANDS * HAIR_POINTS;

    memset(&d, 0, sizeof(d));
    d.size = sizeof(d);
    d.version = AGES_HAIR_COOK_VERSION;
    d.point_count = HAIR_STRANDS * HAIR_POINTS;
    d.curve_count = HAIR_STRANDS;
    d.positions = positions;
    d.curve_offsets = offsets;
    memset(&settings, 0, sizeof(settings));
    settings.size = sizeof(settings);
    settings.version = AGES_HAIR_COOK_VERSION;
    TRY(api->default_cook_settings(target->ctx, &settings));
    settings.points_per_guide = HAIR_POINTS;
    settings.guide_density = 0.5f;
    w.user = h;
    w.write = hair_write;
    h->blob_size = 0u;
    return api->groom_cook(target->ctx, &d, &settings, &w);
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    hair_host* h = (hair_host*)state;
    const ages_hair_api* api = (const ages_hair_api*)target->api;
    if (!h->blob_size) TRY(cook(env, h, target));
    return api->asset_register(target->ctx, 1u, h->blob, h->blob_size);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    hair_host* h = (hair_host*)state;
    const ages_hair_api* api = (const ages_hair_api*)env->system.api;
    uint32_t i;
    for (i = 0u; i < HAIR_INSTANCES; ++i) {
        ages_hair_instance_desc d;
        ages_hair_instance_info info;
        memset(&d, 0, sizeof(d));
        d.size = sizeof(d);
        d.version = AGES_HAIR_STRUCT_VERSION;
        d.groom = 1u;
        TRY(api->instance_create(env->system.ctx, &d, &h->instances[i]));
        memset(&info, 0, sizeof(info));
        info.size = sizeof(info);
        info.version = AGES_HAIR_STRUCT_VERSION;
        TRY(api->instance_info(env->system.ctx, h->instances[i], &info));
        if (info.guide_point_count > HAIR_GUIDE_POINTS_MAX) return AGES_ERR_INTERNAL;
        h->guide_points = info.guide_point_count;
    }
    return AGES_OK;
}

static ages_result frame_step(ages_cli_env* env, void* state)
{
    hair_host* h = (hair_host*)state;
    const ages_hair_api* api = (const ages_hair_api*)env->system.api;
    const ages_space* s = env->space;
    const float unit = 1.0f / s->meters_per_unit;
    const float t = (float)env->frame / 60.0f;
    ages_hair_frame_input in[HAIR_INSTANCES];
    ages_hair_collider ball;
    ages_hair_frame_info info;
    ages_hair_stats stats;
    uint32_t i;

    memset(&ball, 0, sizeof(ball));
    ball.type = AGES_HAIR_COLLIDER_SPHERE;
    ball.radius = 0.05f * unit;
    ball.rot.w = 1.0f;
    ball.a.x = (float)(0.04f + 0.05f * sinf(t * 2.0f)) * unit * s->forward.x + 0.12f * unit * s->up.x;
    ball.a.y = (float)(0.04f + 0.05f * sinf(t * 2.0f)) * unit * s->forward.y + 0.12f * unit * s->up.y;
    ball.a.z = (float)(0.04f + 0.05f * sinf(t * 2.0f)) * unit * s->forward.z + 0.12f * unit * s->up.z;

    for (i = 0u; i < HAIR_INSTANCES; ++i) {
        const float sway = 0.1f * unit * sinf(t * (1.5f + (float)i));
        const float half = 0.25f * sinf(t * 0.7f);
        memset(&in[i], 0, sizeof(in[i]));
        in[i].instance = h->instances[i];
        in[i].flags = AGES_HAIR_FRAME_SIMULATE;
        in[i].dt = (env->frame % 7u == 0u) ? 1.0f / 30.0f : 1.0f / 60.0f;
        in[i].transform.pos.x = sway * s->right.x;
        in[i].transform.pos.y = sway * s->right.y;
        in[i].transform.pos.z = sway * s->right.z;
        in[i].transform.rot.x = sinf(half) * s->up.x;
        in[i].transform.rot.y = sinf(half) * s->up.y;
        in[i].transform.rot.z = sinf(half) * s->up.z;
        in[i].transform.rot.w = cosf(half);
        in[i].transform.scale.x = in[i].transform.scale.y = in[i].transform.scale.z = 1.0f;
        in[i].colliders.data = &ball;
        in[i].colliders.count = 1u;
        in[i].colliders.stride = sizeof(ball);
        in[i].wind_m_s.x = 2.0f * sinf(t) * s->forward.x;
        in[i].wind_m_s.y = 2.0f * sinf(t) * s->forward.y;
        in[i].wind_m_s.z = 2.0f * sinf(t) * s->forward.z;
        in[i].out_deltas.data = h->deltas[i];
        in[i].out_deltas.count = h->guide_points;
        in[i].out_deltas.stride = sizeof(h->deltas[i][0]);
    }

    memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    info.version = AGES_HAIR_STRUCT_VERSION;
    TRY(api->frame_begin(env->system.ctx, in, HAIR_INSTANCES, &info));
    /* Two ranges, the second first: the split must not matter. */
    if (info.item_count > 1u) {
        TRY(api->simulate_range(env->system.ctx, info.item_count / 2u, info.item_count));
        TRY(api->simulate_range(env->system.ctx, 0u, info.item_count / 2u));
    } else if (info.item_count) {
        TRY(api->simulate_range(env->system.ctx, 0u, info.item_count));
    }
    memset(&stats, 0, sizeof(stats));
    stats.size = sizeof(stats);
    stats.version = AGES_HAIR_STRUCT_VERSION;
    TRY(api->frame_end(env->system.ctx, &stats));
    for (i = 0u; i < HAIR_INSTANCES; ++i)
        ages_cli_trace(env, h->deltas[i], (uint64_t)h->guide_points * sizeof(h->deltas[i][0]));
    ages_cli_trace(env, &stats.contact_count, sizeof(stats.contact_count));
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_hair = {
    "hair", 0, sizeof(hair_host), assets, setup, frame_step, 0,
};
