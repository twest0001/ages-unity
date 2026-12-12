/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Virtual shadow maps the way an engine drives them: one sun, two spot lights
 * and a point light, two cameras (one flying), 500 casters of which some move
 * or come and go, and GPU feedback that arrives three frames late. Everything
 * the library returns goes into the trace.
 *
 * The scene uses the CLI's space: metres, Z up, right = -Y. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ages/ages_vsm.h"
#include "scenarios.h"

#define CASTERS 500
#define LIGHTS 4
#define VIEWS 2
#define PAIRS (LIGHTS * VIEWS)
#define LATENCY 3
#define RANGE_BATCH 64

typedef struct scene {
    ages_vsm_view views[VIEWS];
    ages_vsm_light lights[LIGHTS];
    ages_vsm_caster casters[CASTERS];
    ages_vsm_caster_desc desc[CASTERS];
    uint32_t next_instance;
    uint64_t random;
    ages_vsm_gpu_feedback pending[LATENCY];
    uint64_t items, rendered_views, kept_pages, frames_with_feedback;
} scene;

#define CALL(x)                      \
    do {                             \
        const ages_result r_ = (x);  \
        if (r_ < 0) return r_;       \
    } while (0)

static uint32_t next_u32(scene* s)
{
    s->random = s->random * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(s->random >> 33);
}
static float next_range(scene* s, float a, float b) { return a + (b - a) * (float)(next_u32(s) % 65536u) / 65536.0f; }

static ages_vsm_view_desc camera(double x, double y, double z, float yaw)
{
    ages_vsm_view_desc v;
    memset(&v, 0, sizeof v);
    v.size = sizeof v;
    v.version = AGES_VSM_VIEW_DESC_VERSION;
    v.origin[0] = x;
    v.origin[1] = y;
    v.origin[2] = z;
    const float c = cosf(yaw), sn = sinf(yaw);
    const float forward[3] = {c, sn, 0}, right[3] = {sn, -c, 0}, up[3] = {0, 0, 1};
    for (int i = 0; i < 3; ++i) {
        v.world_to_view_rotation[i * 4 + 0] = right[i];
        v.world_to_view_rotation[i * 4 + 1] = up[i];
        v.world_to_view_rotation[i * 4 + 2] = -forward[i];
    }
    v.world_to_view_rotation[15] = 1;
    v.view_to_clip[0] = 1.0f;
    v.view_to_clip[5] = 16.0f / 9.0f;
    v.view_to_clip[11] = -1.0f;
    v.view_to_clip[14] = 0.1f;
    v.viewport_width = 1920;
    v.viewport_height = 1080;
    return v;
}

static ages_vsm_light_desc light(int32_t type, double x, double y, double z, float radius, float dx, float dy, float dz)
{
    ages_vsm_light_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_VSM_LIGHT_DESC_VERSION;
    d.type = type;
    d.position[0] = x;
    d.position[1] = y;
    d.position[2] = z;
    const float len = sqrtf(dx * dx + dy * dy + dz * dz);
    d.direction[0] = dx / len;
    d.direction[1] = dy / len;
    d.direction[2] = dz / len;
    d.radius = radius;
    d.outer_cone_angle = 0.8f;
    d.source_radius = type == AGES_VSM_LIGHT_DIRECTIONAL ? 0.00465f : 0.05f;
    d.lighting_channel_mask = 1;
    return d;
}

static ages_vsm_caster_desc new_caster(scene* s)
{
    ages_vsm_caster_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_VSM_CASTER_DESC_VERSION;
    d.instance_count = 1 + next_u32(s) % 96;
    d.first_instance = s->next_instance;
    s->next_instance += d.instance_count;
    d.flags = AGES_VSM_CASTER_CAST_SHADOW;
    const uint32_t kind = next_u32(s) % 16;
    if (kind == 0) d.flags |= AGES_VSM_CASTER_OFTEN_MOVING;
    if (kind == 1) d.flags |= AGES_VSM_CASTER_DEFORMABLE;
    if (kind == 2) d.flags |= AGES_VSM_CASTER_CLUSTERED;
    d.bounds_center[0] = next_range(s, -30, 30);
    d.bounds_center[1] = next_range(s, -30, 30);
    d.bounds_center[2] = next_range(s, 0, 8);
    d.bounds_radius = next_range(s, 0.2f, 3);
    return d;
}

static ages_result setup(ages_cli_env* env, void* state)
{
    scene* s = (scene*)state;
    const ages_vsm_api* api = (const ages_vsm_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    s->random = 0x1234567u;

    for (int i = 0; i < VIEWS; ++i) {
        const ages_vsm_view_desc v = camera(i * 6.0, i * -4.0, 2.0, (float)i * 1.7f);
        CALL(api->view_create(ctx, &v, &s->views[i]));
    }
    const ages_vsm_light_desc lights[LIGHTS] = {
        light(AGES_VSM_LIGHT_DIRECTIONAL, 0, 0, 0, 0, 0.35f, 0.2f, -1.0f),
        light(AGES_VSM_LIGHT_SPOT, 8, 3, 6, 18, -0.4f, -0.1f, -1.0f),
        light(AGES_VSM_LIGHT_SPOT, -10, -6, 5, 16, 0.5f, 0.3f, -1.0f),
        light(AGES_VSM_LIGHT_POINT, 2, -8, 4, 12, 0, 0, -1),
    };
    for (int i = 0; i < LIGHTS; ++i) CALL(api->light_create(ctx, &lights[i], &s->lights[i]));
    for (int i = 0; i < CASTERS; ++i) s->desc[i] = new_caster(s);
    CALL(api->caster_create(ctx, s->desc, CASTERS, s->casters));
    return AGES_OK;
}

/* What a game does to the scene before it renders frame f. */
static ages_result update(const ages_vsm_api* api, ages_plugin_ctx* ctx, scene* s, uint32_t f)
{
    const double t = f / 60.0;
    const ages_vsm_view_desc v = camera(sin(t * 0.7) * 15.0, t * 2.5, 2.0, (float)(sin(t * 0.3) * 1.2));
    CALL(api->view_update(ctx, s->views[0], &v));

    /* Forty casters orbit; a few others are nudged, replaced or deformed. */
    for (int i = 0; i < 40; ++i) {
        s->desc[i].bounds_center[0] += cos(t + i) * 0.1;
        s->desc[i].bounds_center[1] += sin(t + i) * 0.1;
    }
    CALL(api->caster_update(ctx, s->casters, s->desc, 40));
    for (int k = 0; k < 3; ++k) {
        const uint32_t at = 40 + next_u32(s) % (CASTERS - 40);
        const uint32_t what = next_u32(s) % 4;
        if (what == 0) {
            CALL(api->caster_destroy(ctx, &s->casters[at], 1));
            s->desc[at] = new_caster(s);
            CALL(api->caster_create(ctx, &s->desc[at], 1, &s->casters[at]));
        } else {
            const ages_vsm_caster_event e = {s->casters[at], (int32_t)what, 0};
            CALL(api->caster_notify(ctx, &e, 1));
        }
    }
    if (f % 90 == 45) { /* a lamp is carried somewhere else */
        const ages_vsm_light_desc d =
            light(AGES_VSM_LIGHT_SPOT, 8 + (f % 270) * 0.02, 3, 6, 18, -0.4f, -0.1f, -1.0f);
        CALL(api->light_update(ctx, s->lights[1], &d));
    }
    return AGES_OK;
}

static ages_result trace_items(ages_cli_env* env, const ages_vsm_api* api, ages_plugin_ctx* ctx, scene* s,
                               int32_t phase)
{
    ages_vsm_invalidation_info info;
    CALL(api->invalidation_begin(ctx, phase, &info));
    ages_vsm_invalidation_item* items =
        (ages_vsm_invalidation_item*)malloc((info.end_item_bound + 1u) * sizeof *items);
    if (!items) return AGES_ERR_OUT_OF_MEMORY;
    ages_view view = {items, info.end_item_bound, sizeof *items, 0};
    uint32_t n = 0;
    ages_result r = AGES_OK;
    /* One range call per job batch, then the merged list. */
    for (uint32_t b = 0; r >= 0 && b < info.event_count; b += RANGE_BATCH) {
        const uint32_t end = b + RANGE_BATCH < info.event_count ? b + RANGE_BATCH : info.event_count;
        r = api->invalidation_range(ctx, phase, b, end, 0, &view, &n);
    }
    if (r >= 0) r = api->invalidation_end(ctx, phase, view, &n);
    if (r >= 0) {
        ages_cli_trace(env, &info.event_count, sizeof info.event_count);
        ages_cli_trace(env, items, (uint64_t)n * sizeof *items);
        s->items += n;
    }
    free(items);
    return r;
}

typedef ages_result(AGES_CALL* getter)(ages_plugin_ctx*, ages_view, uint32_t*);

/* Fetch one output array into the trace; returns the buffer (caller frees). */
static ages_result trace_output(ages_cli_env* env, ages_plugin_ctx* ctx, getter get, uint32_t count, uint32_t stride,
                                void** out)
{
    *out = malloc((size_t)(count ? count : 1) * stride);
    if (!*out) return AGES_ERR_OUT_OF_MEMORY;
    const ages_view view = {*out, count, stride, 0};
    uint32_t n = 0;
    CALL(get(ctx, view, &n));
    if (n != count) return AGES_ERR_INTERNAL;
    ages_cli_trace(env, *out, (uint64_t)n * stride);
    return AGES_OK;
}

static ages_result outputs(ages_cli_env* env, const ages_vsm_api* api, ages_plugin_ctx* ctx, scene* s,
                           const ages_vsm_frame_info* info)
{
    void* data = 0;
    ages_result r = trace_output(env, ctx, api->get_light_bindings, info->light_binding_count,
                                 sizeof(ages_vsm_light_binding), &data);
    free(data);
    data = 0;
    if (r >= 0)
        r = trace_output(env, ctx, api->get_next_data, info->next_data_count, sizeof(ages_vsm_next_data), &data);
    if (r >= 0) {
        const ages_vsm_next_data* next = (const ages_vsm_next_data*)data;
        for (uint32_t i = 0; i < info->next_data_count; ++i)
            if (next[i].flags & AGES_VSM_NEXT_KEEP_PAGE) ++s->kept_pages;
    }
    free(data);
    data = 0;
    if (r >= 0)
        r = trace_output(env, ctx, api->get_raster_views, info->raster_view_count, sizeof(ages_vsm_raster_view), &data);
    free(data);
    data = 0;
    if (r >= 0)
        r = trace_output(env, ctx, api->get_dynamic_primitive_bits, info->dynamic_primitive_word_count, 4, &data);
    free(data);
    if (r < 0) return r;
    s->rendered_views += info->raster_view_count;

    const uint32_t n = info->projection_record_count;
    uint32_t* ids = (uint32_t*)malloc((size_t)(n + 1u) * 4u);
    uint8_t* records = (uint8_t*)malloc((size_t)(n + 1u) * AGES_VSM_PROJECTION_RECORD_SIZE);
    if (ids && records) {
        const ages_view id_view = {ids, n, 4, 0};
        const ages_view record_view = {records, n, AGES_VSM_PROJECTION_RECORD_SIZE, 0};
        uint32_t got = 0;
        r = api->get_projection_records(ctx, id_view, record_view, &got);
        if (r >= 0) {
            ages_cli_trace(env, ids, (uint64_t)got * 4u);
            ages_cli_trace(env, records, (uint64_t)got * AGES_VSM_PROJECTION_RECORD_SIZE);
        }
    } else {
        r = AGES_ERR_OUT_OF_MEMORY;
    }
    free(ids);
    free(records);
    return r;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    scene* s = (scene*)state;
    const ages_vsm_api* api = (const ages_vsm_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const uint32_t f = env->frame + 1u;
    CALL(update(api, ctx, s, f));

    ages_vsm_view_light pairs[PAIRS];
    uint32_t pair_count = 0;
    for (int v = 0; v < VIEWS; ++v) {
        for (int l = 0; l < LIGHTS; ++l) {
            if (v == 1 && l == 2 && (f / 40) % 2) continue; /* off screen for a while */
            pairs[pair_count].view = s->views[v];
            pairs[pair_count].light = s->lights[l];
            ++pair_count;
        }
    }
    const ages_vsm_frame_desc desc = {sizeof desc, AGES_VSM_FRAME_DESC_VERSION, f, 0, pairs, pair_count, 0};
    ages_vsm_frame_info info;
    CALL(api->begin_frame(ctx, &desc, &info));
    CALL(trace_items(env, api, ctx, s, AGES_VSM_PHASE_PRE));
    CALL(trace_items(env, api, ctx, s, AGES_VSM_PHASE_POST));
    for (uint32_t p = 0; p < pair_count; ++p) CALL(api->setup_lights_range(ctx, p, p + 1, 0));
    CALL(api->commit_setup(ctx, &info));
    ages_cli_trace(env, &info, sizeof info);
    CALL(outputs(env, api, ctx, s, &info));
    ages_vsm_frame_constants constants;
    CALL(api->get_frame_constants(ctx, &constants));
    ages_cli_trace(env, &constants, sizeof constants);
    CALL(api->end_frame(ctx));

    /* The readback of the frame LATENCY ago: a scene that wants more pages
     * than the pool has until the bias brings the demand down. */
    ages_vsm_gpu_feedback* slot = &s->pending[f % LATENCY];
    if (slot->size) {
        CALL(api->submit_feedback(ctx, slot));
        ++s->frames_with_feedback;
    }
    float bias = 0;
    memcpy(&bias, &constants.words[37], 4);
    const double wanted = (2300.0 + 700.0 * sin(f / 25.0)) * pow(4.0, -(double)bias);
    memset(slot, 0, sizeof *slot);
    slot->size = sizeof *slot;
    slot->version = AGES_VSM_GPU_FEEDBACK_VERSION;
    slot->frame_number = f;
    slot->free_physical_pages = 2048 - (int32_t)wanted;
    slot->global_resolution_lod_bias = bias;
    slot->stat_count = AGES_VSM_STAT_COUNT;
    slot->stats[AGES_VSM_STAT_REQUESTED_PAGES] = (uint32_t)wanted;

    ages_vsm_stats stats;
    CALL(api->get_stats(ctx, &stats));
    ages_cli_trace(env, &stats, sizeof stats);
    return AGES_OK;
}

static void teardown(ages_cli_env* env, void* state)
{
    const scene* s = (const scene*)state;
    (void)env;
    printf("vsm: %llu invalidation items, %llu raster views, %llu kept maps, %llu feedbacks\n",
           (unsigned long long)s->items, (unsigned long long)s->rendered_views, (unsigned long long)s->kept_pages,
           (unsigned long long)s->frames_with_feedback);
}

const ages_cli_scenario ages_cli_scenario_vsm = {
    "vsm", 0, sizeof(scene), 0, setup, frame, teardown,
};
