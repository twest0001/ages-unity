/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_anim: a 40-bone procedural skeleton, three looping clips (events and
 * root motion; the third is additive) and 64 players driven by seeded play and
 * param commands. Poses, root motion, curves and events go into the trace. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "ages/ages_anim.h"
#include "scenarios.h"

#define BONES 40
#define CLIPS 3
#define PLAYERS 64
#define LAYERS 3
#define MAX_EVENTS 8
#define CURVES 2
#define PI 3.14159265f

#define SKELETON_ID 1ull
#define CLIP_ID 10ull /* + clip index */
#define MASK_ID 20ull

typedef struct blob {
    void* data;
    uint64_t size;
} blob;

typedef struct anim_state {
    blob skeleton, mask, clips[CLIPS]; /* cooked once, registered on every image */
    ages_anim_player players[PLAYERS];
    uint32_t lcg;
    ages_transform poses[PLAYERS * BONES];
    ages_transform root_motion[PLAYERS];
    float curves[PLAYERS * CURVES];
    ages_anim_event events[PLAYERS * MAX_EVENTS];
    uint32_t event_counts[PLAYERS];
} anim_state;

static uint32_t next_random(anim_state* s)
{
    s->lcg = s->lcg * 1664525u + 1013904223u;
    return s->lcg >> 8;
}

static float random_float(anim_state* s) { return (float)(next_random(s) % 10000u) / 10000.0f; }

static ages_result AGES_CALL blob_write(void* user, const void* data, uint64_t size)
{
    blob* b = (blob*)user;
    free(b->data);
    b->data = malloc((size_t)size); /* 16-byte aligned on 64-bit targets */
    if (!b->data) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(b->data, data, (size_t)size);
    b->size = size;
    return AGES_OK;
}

static ages_quat axis_angle(float x, float y, float z, float angle)
{
    const float s = sinf(angle * 0.5f) / sqrtf(x * x + y * y + z * z);
    const ages_quat q = {x * s, y * s, z * s, cosf(angle * 0.5f)};
    return q;
}

static ages_transform bone(ages_quat rot, float x, float y, float z)
{
    ages_transform t;
    memset(&t, 0, sizeof t);
    t.rot = rot;
    t.pos.x = x;
    t.pos.y = y;
    t.pos.z = z;
    t.scale.x = t.scale.y = t.scale.z = 1.0f;
    return t;
}

static ages_result cook_skeleton(ages_cli_env* env, anim_state* s, const ages_anim_api* api, ages_plugin_ctx* ctx)
{
    static char names[BONES][8];
    static const char* name_ptrs[BONES];
    int32_t parents[BONES];
    ages_transform ref[BONES];
    float weights[BONES];
    for (int i = 0; i < BONES; ++i) {
        names[i][0] = 'b';
        names[i][1] = (char)('0' + i / 10);
        names[i][2] = (char)('0' + i % 10);
        names[i][3] = 0;
        name_ptrs[i] = names[i];
        parents[i] = i == 0 ? -1 : (i - 1) / 2;
        ref[i] = bone(axis_angle(1.0f, 0.3f, 0.2f, i ? 0.05f * (float)(i % 5) : 0.0f), i ? 0.05f * (float)(i % 3) : 0.0f,
                      0.0f, i ? 0.15f : 0.0f);
        weights[i] = i >= 8 ? 1.0f : 0.0f;
    }
    ages_skeleton_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_SKELETON_DESC_VERSION;
    d.bone_count = BONES;
    d.parents = parents;
    d.names = name_ptrs;
    d.ref_local = ref;
    const ages_writer w = {&s->skeleton, blob_write};
    ages_result r = api->skeleton_cook(ctx, &d, &w);
    if (r < 0) return r;
    r = api->asset_register(ctx, SKELETON_ID, s->skeleton.data, s->skeleton.size, AGES_ASSET_REG_COPY);
    if (r < 0) return r;
    const ages_writer m = {&s->mask, blob_write};
    (void)env;
    return api->mask_cook(ctx, SKELETON_ID, weights, BONES, &m);
}

static ages_result cook_clip(ages_cli_env* env, anim_state* s, const ages_anim_api* api, ages_plugin_ctx* ctx, int c)
{
    const uint32_t frames = c == 1 ? 25u : 31u;
    const int additive = c == 2;
    ages_transform* data = (ages_transform*)malloc(sizeof(ages_transform) * frames * BONES);
    float curve_data[31 * CURVES];
    if (!data) return AGES_ERR_OUT_OF_MEMORY;
    const ages_vec3 up = env->space->up, forward = env->space->forward;
    for (uint32_t f = 0; f < frames; ++f) {
        const float u = (float)f / (float)(frames - 1);
        curve_data[f * CURVES] = u;
        curve_data[f * CURVES + 1] = (float)c + sinf(u * 2.0f * PI);
        for (int i = 0; i < BONES; ++i) {
            const float swing = (0.2f + 0.1f * (float)c) * sinf(u * 2.0f * PI + 0.4f * (float)i);
            ages_transform t = bone(axis_angle(0.2f, 1.0f, 0.1f, swing), i ? 0.05f * (float)(i % 3) : 0.0f, 0.0f,
                                    i ? 0.15f : 0.0f);
            if (additive) {
                t = bone(axis_angle(0.0f, 0.0f, 1.0f, 0.3f * swing), 0.0f, 0.0f, 0.0f);
            } else if (i == 0) { /* the root walks forward, and the second clip turns */
                const float distance = (c == 1 ? 3.0f : 1.2f) * u;
                t = bone(axis_angle(up.x, up.y, up.z, c == 1 ? 0.5f * u : 0.0f), forward.x * distance,
                         forward.y * distance, forward.z * distance);
            }
            data[f * BONES + (uint32_t)i] = t;
        }
    }
    const float duration = (float)(frames - 1) / 30.0f;
    ages_clip_event events[4];
    memset(events, 0, sizeof events);
    const char* event_names[4] = {"left", "right", "swing", "step"};
    const float starts[4] = {0.0f, 0.5f, 0.2f, 0.75f};
    const float ends[4] = {0.0f, 0.5f, 0.45f, 0.75f};
    const int32_t kinds[4] = {AGES_CLIP_EVENT_SYNC, AGES_CLIP_EVENT_SYNC, AGES_CLIP_EVENT_WINDOW,
                              AGES_CLIP_EVENT_MARKER};
    for (int e = 0; e < 4; ++e) {
        events[e].start_time = starts[e] * duration;
        events[e].end_time = ends[e] * duration;
        events[e].kind = kinds[e];
        events[e].name_id = ages_name_id(event_names[e]);
    }
    const char* curve_names[CURVES] = {"phase", "wave"};
    ages_clip_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_CLIP_DESC_VERSION;
    d.frame_count = frames;
    d.track_count = BONES;
    d.sample_rate = 30.0f;
    d.flags = AGES_CLIP_LOOPING | (additive ? AGES_CLIP_ADDITIVE : 0u);
    d.frames = data;
    d.curve_count = CURVES;
    d.curve_names = curve_names;
    d.curve_values = curve_data;
    d.events = events;
    d.event_count = 4;
    d.root_motion_bone = additive ? AGES_ANIM_NO_BONE : 0;
    d.root_motion_mode = additive ? AGES_ROOT_MOTION_NONE : AGES_ROOT_MOTION_EXTRACT;
    d.compression = c == 0 ? AGES_CLIP_COMPRESS_RAW : AGES_CLIP_COMPRESS_ACL;
    const ages_writer w = {&s->clips[c], blob_write};
    const ages_result r = api->clip_cook(ctx, SKELETON_ID, &d, &w);
    free(data);
    return r;
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    anim_state* s = (anim_state*)state;
    const ages_anim_api* api = (const ages_anim_api*)target->api;
    ages_plugin_ctx* ctx = target->ctx;
    ages_result r;
    if (!s->skeleton.data) {
        r = cook_skeleton(env, s, api, ctx);
        if (r < 0) return r;
        for (int c = 0; c < CLIPS; ++c) {
            r = cook_clip(env, s, api, ctx, c);
            if (r < 0) return r;
        }
    } else {
        r = api->asset_register(ctx, SKELETON_ID, s->skeleton.data, s->skeleton.size, AGES_ASSET_REG_COPY);
        if (r < 0) return r;
    }
    r = api->asset_register(ctx, MASK_ID, s->mask.data, s->mask.size, AGES_ASSET_REG_COPY);
    if (r < 0) return r;
    for (int c = 0; c < CLIPS; ++c) {
        r = api->asset_register(ctx, CLIP_ID + (uint64_t)c, s->clips[c].data, s->clips[c].size,
                                c == 1 ? AGES_ASSET_REG_RETAIN : AGES_ASSET_REG_COPY);
        if (r < 0) return r;
    }
    return AGES_OK;
}

static ages_result create_player(ages_cli_env* env, anim_state* s, int i)
{
    const ages_anim_api* api = (const ages_anim_api*)env->system.api;
    const uint32_t curve_ids[CURVES] = {ages_name_id("wave"), ages_name_id("phase")};
    ages_anim_player_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_ANIM_PLAYER_DESC_VERSION;
    d.skeleton = SKELETON_ID;
    d.layer_count = LAYERS;
    d.user_data = (uint64_t)i;
    d.curve_name_ids = curve_ids;
    d.curve_count = CURVES;
    ages_result r = api->player_create(env->system.ctx, &d, &s->players[i]);
    if (r < 0) return r;
    ages_anim_layer_desc layer;
    memset(&layer, 0, sizeof layer);
    layer.size = sizeof layer;
    layer.version = AGES_ANIM_LAYER_DESC_VERSION;
    layer.mode = AGES_ANIM_LAYER_OVERRIDE;
    layer.weight = 0.8f;
    layer.mask = MASK_ID;
    r = api->player_set_layer(env->system.ctx, s->players[i], 1, &layer);
    if (r < 0) return r;
    layer.mode = AGES_ANIM_LAYER_ADDITIVE;
    layer.weight = 0.5f;
    layer.mask = 0;
    return api->player_set_layer(env->system.ctx, s->players[i], 2, &layer);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    anim_state* s = (anim_state*)state;
    s->lcg = 777u;
    for (int i = 0; i < PLAYERS; ++i) {
        const ages_result r = create_player(env, s, i);
        if (r < 0) return r;
    }
    return AGES_OK;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    anim_state* s = (anim_state*)state;
    const ages_anim_api* api = (const ages_anim_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    ages_anim_play_cmd plays[16];
    ages_anim_param_cmd params[16];
    memset(plays, 0, sizeof plays);
    memset(params, 0, sizeof params);
    const uint32_t play_count = next_random(s) % 6u, param_count = next_random(s) % 6u;
    for (uint32_t i = 0; i < play_count; ++i) {
        ages_anim_play_cmd* c = &plays[i];
        c->player = s->players[next_random(s) % PLAYERS];
        c->layer = next_random(s) % LAYERS;
        const uint32_t clip = c->layer == 2 ? 2u : next_random(s) % 2u;
        c->clip = CLIP_ID + clip;
        c->flags = next_random(s) % 4u == 0 ? AGES_ANIM_PLAY_ADD_SLOT : 0u;
        if (next_random(s) % 8u == 0) c->flags |= AGES_ANIM_PLAY_ONCE;
        c->start_time = random_float(s);
        c->rate = next_random(s) % 10u == 0 ? -1.0f : 0.5f + random_float(s);
        c->weight = 0.3f + 0.7f * random_float(s);
        c->blend_time = next_random(s) % 5u == 0 ? 0.0f : 0.3f * random_float(s);
        c->blend_kind = (int32_t)(next_random(s) % 3u);
        c->sync_group = c->layer == 0 && next_random(s) % 2u ? ages_name_id("loco") : 0u;
    }
    for (uint32_t i = 0; i < param_count; ++i) {
        ages_anim_param_cmd* c = &params[i];
        c->player = s->players[next_random(s) % PLAYERS];
        c->param = 1 + (int32_t)(next_random(s) % 5u);
        c->layer = next_random(s) % LAYERS;
        c->slot = next_random(s) % 4u;
        c->value = random_float(s);
        c->blend_time = 0.2f * random_float(s);
        if (c->param == AGES_ANIM_PARAM_SLOT_WEIGHT) { /* only slots that hold a clip */
            ages_anim_slot_state slots[AGES_ANIM_MAX_LAYER_SLOTS];
            uint32_t count = 0;
            const ages_result got = api->player_get_slots(ctx, c->player, c->layer, slots, AGES_ANIM_MAX_LAYER_SLOTS,
                                                          &count);
            if (got < 0) return got;
            ages_cli_trace(env, slots, sizeof slots);
            if (!slots[c->slot].clip) c->param = AGES_ANIM_PARAM_RATE;
        }
    }
    uint32_t failed = 0;
    ages_result r = api->apply_commands(ctx, plays, play_count, params, param_count, &failed);
    if (r < 0) return r;
    if (failed) return AGES_ERR_INTERNAL; /* every command above is valid */

    uint32_t pose_offsets[PLAYERS], curve_offsets[PLAYERS];
    for (uint32_t i = 0; i < PLAYERS; ++i) {
        pose_offsets[i] = i * BONES;
        curve_offsets[i] = i * CURVES;
    }
    memset(s->events, 0, sizeof s->events);
    ages_anim_frame f;
    memset(&f, 0, sizeof f);
    f.size = sizeof f;
    f.version = AGES_ANIM_FRAME_VERSION;
    f.dt = 1.0f / 60.0f;
    f.flags = env->frame % 3 == 0 ? AGES_ANIM_FRAME_OUT_MODEL : 0u;
    f.players = s->players;
    f.player_count = PLAYERS;
    f.poses = s->poses;
    f.pose_offsets = pose_offsets;
    f.root_motion = s->root_motion;
    f.curves = s->curves;
    f.curve_offsets = curve_offsets;
    f.events = s->events;
    f.event_counts = s->event_counts;
    f.max_events_per_player = MAX_EVENTS;
    for (uint32_t begin = 0; begin < PLAYERS; begin += 17)
        api->evaluate_range(ctx, &f, begin, begin + 17 < PLAYERS ? begin + 17 : PLAYERS, 0);
    ages_cli_trace(env, s->poses, sizeof s->poses);
    ages_cli_trace(env, s->root_motion, sizeof s->root_motion);
    ages_cli_trace(env, s->curves, sizeof s->curves);
    ages_cli_trace(env, s->event_counts, sizeof s->event_counts);
    ages_cli_trace(env, s->events, sizeof s->events);

    if (env->frame % 37 == 36) { /* handle reuse crosses swaps */
        const int i = (int)(next_random(s) % PLAYERS);
        r = api->player_destroy(ctx, s->players[i]);
        if (r < 0) return r;
        r = create_player(env, s, i);
        if (r < 0) return r;
        ages_cli_trace(env, &s->players[i].id, sizeof s->players[i].id);
    }
    return AGES_OK;
}

static void teardown(ages_cli_env* env, void* state)
{
    anim_state* s = (anim_state*)state;
    (void)env;
    free(s->skeleton.data);
    free(s->mask.data);
    for (int c = 0; c < CLIPS; ++c) free(s->clips[c].data);
}

const ages_cli_scenario ages_cli_scenario_anim = {
    "anim", 0, sizeof(anim_state), assets, setup, frame, teardown,
};
