/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_motion: a 13-bone procedural biped, 12 looping locomotion clips, a
 * schema and database cooked from them; 16 motion-matching characters steering
 * along changing trajectories, 16 inertializers with periodic requests, 8
 * root-motion warpers and 4 pose warpers. ages_anim cooks the skeleton and the
 * clips. Everything the runtimes output goes into the trace. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "ages/ages_anim.h"
#include "ages/ages_motion.h"
#include "scenarios.h"

#include "scenarios_motion_content.h"
#include "scenarios_motion_settings.h"

#define CHARACTERS 16
#define WARPERS 8
#define POSE_WARPERS 4
#define MAX_EVENTS 4
#define HISTORY 20 /* 1/3 s at 60 Hz */
#define PI 3.14159265f

#define WARP_CLIP 1   /* the forward walk carries a warp window */

typedef struct blob {
    void* data;
    uint64_t size;
} blob;

typedef struct mover {
    ages_vec3 position, velocity;
    ages_quat facing;
    ages_trajectory_sample history[HISTORY];
} mover;

typedef struct motion_state {
    blob skeleton, schema, database, clips[CLIPS]; /* cooked once, registered on every image */
    ages_mm_character characters[CHARACTERS];
    ages_inertializer inertializers[CHARACTERS];
    ages_warper warpers[WARPERS];
    ages_pose_warper pose_warpers[POSE_WARPERS];
    mover movers[CHARACTERS];
    ages_transform warp_world[WARPERS];
    ages_transform poses[CHARACTERS * BONES];
    ages_transform smoothed[CHARACTERS * BONES];
    ages_transform warped[POSE_WARPERS * BONES];
    ages_transform root_motion[CHARACTERS];
    ages_mm_result results[CHARACTERS];
    ages_anim_event events[CHARACTERS * MAX_EVENTS];
    uint32_t event_counts[CHARACTERS];
} motion_state;

/* right, forward (m/s), turn (rad/s), stride period (s), thigh swing (rad) */
static const float kGaits[CLIPS][5] = {
    {0.0f, 0.0f, 0.0f, 2.0f, 0.02f},  {0.0f, 1.5f, 0.0f, 1.0f, 0.45f},  {0.0f, -1.2f, 0.0f, 1.0f, 0.35f},
    {-1.2f, 0.0f, 0.0f, 1.0f, 0.3f},  {1.2f, 0.0f, 0.0f, 1.0f, 0.3f},   {0.0f, 4.0f, 0.0f, 0.6666667f, 0.8f},
    {0.0f, 1.5f, -1.5f, 1.0f, 0.4f},  {0.0f, 1.5f, 1.5f, 1.0f, 0.4f},   {0.0f, 4.0f, -1.5f, 0.6666667f, 0.7f},
    {0.0f, 4.0f, 1.5f, 0.6666667f, 0.7f}, {0.0f, 0.0f, -2.0f, 1.0f, 0.2f}, {0.0f, 0.0f, 2.0f, 1.0f, 0.2f},
};
static const int32_t kParents[BONES] = {-1, 0, 1, 2, 3, 1, 5, 6, 1, 8, 0, 10, 10};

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

/* ---- maths in the host's space ------------------------------------------- */

static ages_vec3 add(ages_vec3 a, ages_vec3 b)
{
    const ages_vec3 v = {a.x + b.x, a.y + b.y, a.z + b.z};
    return v;
}

static ages_vec3 scale(ages_vec3 a, float s)
{
    const ages_vec3 v = {a.x * s, a.y * s, a.z * s};
    return v;
}

/* (right, up, forward) metres as a host vector in host units */
static ages_vec3 local(const ages_space* sp, float right, float up, float forward)
{
    return scale(add(add(scale(sp->right, right), scale(sp->up, up)), scale(sp->forward, forward)),
                 1.0f / sp->meters_per_unit);
}

static ages_quat axis_angle(ages_vec3 axis, float angle)
{
    const float s = sinf(angle * 0.5f);
    const ages_quat q = {axis.x * s, axis.y * s, axis.z * s, cosf(angle * 0.5f)};
    return q;
}

static ages_quat multiply(ages_quat a, ages_quat b)
{
    ages_quat q = {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                   a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
    const float n = 1.0f / sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    q.x *= n, q.y *= n, q.z *= n, q.w *= n;
    return q;
}

static ages_vec3 rotate(ages_quat q, ages_vec3 v)
{
    const ages_vec3 u = {q.x, q.y, q.z};
    const ages_vec3 t = {2.0f * (u.y * v.z - u.z * v.y), 2.0f * (u.z * v.x - u.x * v.z),
                         2.0f * (u.x * v.y - u.y * v.x)};
    const ages_vec3 c = {u.y * t.z - u.z * t.y, u.z * t.x - u.x * t.z, u.x * t.y - u.y * t.x};
    return add(add(v, scale(t, q.w)), c);
}

static ages_transform transform(ages_quat rot, ages_vec3 pos)
{
    ages_transform t;
    memset(&t, 0, sizeof t);
    t.rot = rot;
    t.pos = pos;
    t.scale.x = t.scale.y = t.scale.z = 1.0f;
    return t;
}

/* ---- content -------------------------------------------------------------- */

static void gait_frame(const ages_space* sp, int clip, float time, float cycle, ages_transform* out)
{
    const float* g = kGaits[clip];
    const float speed = sqrtf(g[0] * g[0] + g[1] * g[1]);
    const float fr = speed > 0.0f ? g[0] / speed : 0.0f, ff = speed > 0.0f ? g[1] / speed : 1.0f;
    const ages_quat none = {0.0f, 0.0f, 0.0f, 1.0f};
    const float offsets[BONES][3] = {{0, 0, 0},      {0, 1.0f, 0},     {-0.1f, 0, 0},   {0, -0.45f, 0},
                                     {0, -0.45f, 0}, {0.1f, 0, 0},     {0, -0.45f, 0},  {0, -0.45f, 0},
                                     {0, 0.3f, 0},   {0, 0.4f, 0},     {0, 0, 0},       {-0.1f, 0.1f, 0},
                                     {0.1f, 0.1f, 0}};
    for (int i = 0; i < BONES; ++i) out[i] = transform(none, local(sp, offsets[i][0], offsets[i][1], offsets[i][2]));
    for (int side = 0; side < 2; ++side) {
        const float p = (cycle + (side ? 0.5f : 0.0f)) * 2.0f * PI;
        const float swing = g[4] * sinf(p);
        const int thigh = side ? 5 : 2, calf = side ? 6 : 3, ik = side ? 12 : 11;
        out[thigh].rot = multiply(axis_angle(sp->right, -swing * ff), axis_angle(sp->forward, swing * fr));
        out[calf].rot = axis_angle(sp->right, g[4] * (0.6f + 0.6f * cosf(p)));
        out[ik].pos = local(sp, (side ? 0.1f : -0.1f) + 0.8f * sinf(swing) * fr, 0.1f, 0.8f * sinf(swing) * ff);
    }
    const float angle = g[2] * time;
    float x = g[0] * time, z = g[1] * time;
    if (g[2] != 0.0f) {
        x = (g[0] * sinf(angle) + g[1] * (1.0f - cosf(angle))) / g[2];
        z = (-g[0] * (1.0f - cosf(angle)) + g[1] * sinf(angle)) / g[2];
    }
    out[0] = transform(axis_angle(sp->up, angle), local(sp, x, 0.0f, z));
}

static ages_result cook_skeleton(ages_cli_env* env, motion_state* s, const ages_anim_api* anim,
                                 ages_plugin_ctx* ctx)
{
    static const char* names[BONES] = {"root",   "pelvis", "thigh_l", "calf_l", "foot_l",  "thigh_r", "calf_r",
                                       "foot_r", "spine",  "head",    "ik_root", "ik_foot_l", "ik_foot_r"};
    ages_transform ref[BONES];
    gait_frame(env->space, 0, 0.0f, 0.0f, ref);
    ages_skeleton_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_SKELETON_DESC_VERSION;
    d.bone_count = BONES;
    d.parents = kParents;
    d.names = names;
    d.ref_local = ref;
    const ages_writer w = {&s->skeleton, blob_write};
    const ages_result r = anim->skeleton_cook(ctx, &d, &w);
    if (r < 0) return r;
    return anim->asset_register(ctx, SKELETON_ID, s->skeleton.data, s->skeleton.size, AGES_ASSET_REG_COPY);
}

static ages_result cook_clip(ages_cli_env* env, motion_state* s, const ages_anim_api* anim, ages_plugin_ctx* ctx,
                             int c)
{
    const uint32_t per_cycle = (uint32_t)(kGaits[c][3] * 30.0f + 0.5f);
    const uint32_t cycles = c == 0 ? 1u : 2u, frames = per_cycle * cycles + 1u;
    ages_transform* data = (ages_transform*)malloc(sizeof(ages_transform) * frames * BONES);
    if (!data) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t f = 0; f < frames; ++f)
        gait_frame(env->space, c, (float)f / 30.0f, (float)(f % per_cycle) / (float)per_cycle, data + f * BONES);

    ages_clip_event events[5];
    memset(events, 0, sizeof events);
    uint32_t count = 0;
    for (uint32_t k = 0; k < cycles; ++k)
        for (int side = 0; side < 2; ++side) {
            ages_clip_event* e = &events[count++];
            e->start_time = ((float)k + 0.5f * (float)side) * (float)per_cycle / 30.0f;
            e->end_time = e->start_time + 0.3f * (float)per_cycle / 30.0f;
            e->kind = AGES_CLIP_EVENT_CONTACT;
            e->params[0] = side ? 7.0f : 4.0f;
        }
    if (c == WARP_CLIP) {
        ages_clip_event* e = &events[count++];
        e->start_time = 0.5f;
        e->end_time = 1.5f;
        e->kind = AGES_CLIP_EVENT_WARP;
        e->name_id = ages_name_id("ledge");
    }

    ages_clip_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_CLIP_DESC_VERSION;
    d.frame_count = frames;
    d.track_count = BONES;
    d.sample_rate = 30.0f;
    d.flags = AGES_CLIP_LOOPING;
    d.frames = data;
    d.events = events;
    d.event_count = count;
    d.root_motion_bone = 0;
    d.root_motion_mode = AGES_ROOT_MOTION_EXTRACT;
    d.compression = c % 2 ? AGES_CLIP_COMPRESS_ACL : AGES_CLIP_COMPRESS_RAW;
    const ages_writer w = {&s->clips[c], blob_write};
    const ages_result r = anim->clip_cook(ctx, SKELETON_ID, &d, &w);
    free(data);
    return r;
}

/* The cook inputs and settings are the derived structs of ages_motion_defs.h,
 * kept as desc images written by systems/motion/tests/host_settings.cpp. */
static ages_result cook_schema(motion_state* s, const ages_motion_api* api, ages_plugin_ctx* ctx)
{
    uint64_t desc[sizeof motion_schema_words / sizeof motion_schema_words[0]];
    const ages_writer w = {&s->schema, blob_write};
    return api->schema_cook(ctx, SKELETON_ID, desc_image_load(&motion_schema, desc), &w);
}

static ages_result cook_database(motion_state* s, const ages_motion_api* api, ages_plugin_ctx* ctx)
{
    uint64_t desc[sizeof motion_database_words / sizeof motion_database_words[0]];
    const ages_writer w = {&s->database, blob_write};
    return api->database_cook(ctx, desc_image_load(&motion_database, desc), &w);
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    motion_state* s = (motion_state*)state;
    const ages_motion_api* api = (const ages_motion_api*)target->api;
    ages_plugin_ctx* ctx = target->ctx;
    ages_result r;
    if (!s->skeleton.data) {
        ages_loader_plugin* plugin = 0;
        ages_loader_binding anim;
        r = ages_loader_find("anim", &plugin);
        if (r < 0) return r;
        r = ages_loader_get(plugin, &anim);
        if (r < 0) return r;
        const ages_anim_api* cooker = (const ages_anim_api*)anim.api;
        r = cook_skeleton(env, s, cooker, anim.ctx);
        if (r < 0) return r;
        for (int c = 0; c < CLIPS; ++c) {
            r = cook_clip(env, s, cooker, anim.ctx, c);
            if (r < 0) return r;
        }
    }
    r = api->asset_register(ctx, SKELETON_ID, s->skeleton.data, s->skeleton.size, AGES_ASSET_REG_COPY);
    if (r < 0) return r;
    for (int c = 0; c < CLIPS; ++c) {
        r = api->asset_register(ctx, CLIP_ID + (uint64_t)c, s->clips[c].data, s->clips[c].size,
                                c == 5 ? AGES_ASSET_REG_RETAIN : AGES_ASSET_REG_COPY);
        if (r < 0) return r;
    }
    if (!s->schema.data) {
        r = cook_schema(s, api, ctx);
        if (r < 0) return r;
    }
    r = api->asset_register(ctx, SCHEMA_ID, s->schema.data, s->schema.size, AGES_ASSET_REG_COPY);
    if (r < 0) return r;
    if (!s->database.data) {
        r = cook_database(s, api, ctx);
        if (r < 0) return r;
    }
    return api->asset_register(ctx, DATABASE_ID, s->database.data, s->database.size, AGES_ASSET_REG_COPY);
}

/* ---- instances ------------------------------------------------------------ */

static ages_result create_character(ages_cli_env* env, motion_state* s, int i)
{
    const ages_motion_api* api = (const ages_motion_api*)env->system.api;
    const ages_asset_id database = DATABASE_ID;
    uint64_t settings[sizeof motion_character_settings_0_words / sizeof motion_character_settings_0_words[0]];
    ages_mm_character_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_MM_CHARACTER_DESC_VERSION;
    d.skeleton = SKELETON_ID;
    d.databases = &database;
    d.database_count = 1;
    d.settings = desc_image_load(motion_character_settings[i % 12], settings);
    d.user_data = (uint64_t)i;
    return api->mm_create(env->system.ctx, &d, &s->characters[i]);
}

static ages_result create_inertializer(ages_cli_env* env, motion_state* s, int i)
{
    const ages_motion_api* api = (const ages_motion_api*)env->system.api;
    uint64_t settings[sizeof motion_inertializer_settings_0_words / sizeof motion_inertializer_settings_0_words[0]];
    ages_inertializer_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_INERTIALIZER_DESC_VERSION;
    d.skeleton = SKELETON_ID;
    d.settings = desc_image_load(motion_inertializer_settings[i % 2], settings);
    d.user_data = (uint64_t)i;
    return api->inertializer_create(env->system.ctx, &d, &s->inertializers[i]);
}

static ages_result create_warper(ages_cli_env* env, motion_state* s, int i)
{
    const ages_motion_api* api = (const ages_motion_api*)env->system.api;
    const ages_quat none = {0.0f, 0.0f, 0.0f, 1.0f};
    const ages_vec3 zero = {0.0f, 0.0f, 0.0f};
    ages_warper_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_WARPER_DESC_VERSION;
    d.user_data = (uint64_t)i;
    s->warp_world[i] = transform(none, zero);
    return api->warper_create(env->system.ctx, &d, &s->warpers[i]);
}

static ages_result create_pose_warper(ages_cli_env* env, motion_state* s, int i)
{
    const ages_motion_api* api = (const ages_motion_api*)env->system.api;
    static const int32_t spine[1] = {8};
    static const int32_t ik_feet[2] = {11, 12};
    static const ages_stride_leg legs[2] = {{11, 4, 2, 0}, {12, 7, 5, 0}};
    ages_pose_warper_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_POSE_WARPER_DESC_VERSION;
    d.skeleton = SKELETON_ID;
    d.features = AGES_POSE_WARP_ORIENTATION | AGES_POSE_WARP_STRIDE;
    d.spine_bones = spine;
    d.spine_count = 1;
    d.ik_foot_bones = ik_feet;
    d.ik_foot_count = 2;
    d.legs = legs;
    d.leg_count = 2;
    d.pelvis_bone = 1;
    d.user_data = (uint64_t)i;
    return api->pose_warper_create(env->system.ctx, &d, &s->pose_warpers[i]);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    motion_state* s = (motion_state*)state;
    ages_result r;
    for (int i = 0; i < CHARACTERS; ++i) {
        mover* m = &s->movers[i];
        m->facing = axis_angle(env->space->up, (float)i * 0.4f);
        m->position = local(env->space, (float)(i % 4) * 2.0f, 0.0f, (float)(i / 4) * 2.0f);
        for (int k = 0; k < HISTORY; ++k) {
            m->history[k].position = m->position;
            m->history[k].facing = m->facing;
        }
        r = create_character(env, s, i);
        if (r < 0) return r;
        r = create_inertializer(env, s, i);
        if (r < 0) return r;
    }
    for (int i = 0; i < WARPERS; ++i) {
        r = create_warper(env, s, i);
        if (r < 0) return r;
    }
    for (int i = 0; i < POSE_WARPERS; ++i) {
        r = create_pose_warper(env, s, i);
        if (r < 0) return r;
    }
    return AGES_OK;
}

/* ---- one frame ------------------------------------------------------------ */

/* Steering that changes every two seconds. */
static void desired(const ages_cli_env* env, int i, float* right, float* forward, float* turn)
{
    static const float table[6][3] = {{0, 0, 0},     {0, 1.5f, 0},  {0, 4.0f, 0},
                                      {-1.2f, 0, 0}, {0, 4.0f, 1.5f}, {0, -1.2f, 0}};
    const uint32_t k = ((uint32_t)i * 5u + (env->frame / 120u) * 7u) % 6u;
    *right = table[k][0];
    *forward = table[k][1];
    *turn = table[k][2];
}

static ages_result update_characters(ages_cli_env* env, motion_state* s, float dt)
{
    const ages_motion_api* api = (const ages_motion_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    ages_trajectory_sample samples[CHARACTERS][4];
    ages_mm_input inputs[CHARACTERS];
    uint32_t pose_offsets[CHARACTERS];
    memset(samples, 0, sizeof samples);
    memset(inputs, 0, sizeof inputs);
    for (int i = 0; i < CHARACTERS; ++i) {
        mover* m = &s->movers[i];
        float right, forward, turn;
        desired(env, i, &right, &forward, &turn);
        samples[i][0] = m->history[env->frame % HISTORY];
        samples[i][0].time = -1.0f / 3.0f;
        ages_trajectory_predict_desc d;
        memset(&d, 0, sizeof d);
        d.size = sizeof d;
        d.version = AGES_TRAJECTORY_PREDICT_DESC_VERSION;
        d.position = m->position;
        d.facing = m->facing;
        d.velocity = m->velocity;
        d.desired_velocity = rotate(m->facing, local(env->space, right, 0.0f, forward));
        d.desired_facing = multiply(axis_angle(env->space->up, turn / 3.0f), m->facing);
        d.velocity_half_life = 0.2f;
        d.facing_half_life = 0.1f;
        d.sample_count = 3;
        d.sample_dt = 1.0f / 3.0f;
        const ages_result r = api->trajectory_predict(ctx, &d, &samples[i][1]);
        if (r < 0) return r;
        m->history[env->frame % HISTORY].position = m->position;
        m->history[env->frame % HISTORY].facing = m->facing;

        inputs[i].world_from_model = transform(m->facing, m->position);
        inputs[i].trajectory = samples[i];
        inputs[i].trajectory_count = 4;
        inputs[i].play_rate_multiplier = 1.0f;
        if (env->frame % 97 == (uint32_t)i) inputs[i].flags = AGES_MM_INPUT_INTERRUPT | AGES_MM_INPUT_FORCE_SEARCH;
        pose_offsets[i] = (uint32_t)i * BONES;
    }
    memset(s->results, 0, sizeof s->results);
    memset(s->events, 0, sizeof s->events);
    ages_mm_frame f;
    memset(&f, 0, sizeof f);
    f.size = sizeof f;
    f.version = AGES_MM_FRAME_VERSION;
    f.dt = dt;
    f.instances = s->characters;
    f.instance_count = CHARACTERS;
    f.inputs = inputs;
    f.poses = s->poses;
    f.pose_offsets = pose_offsets;
    f.root_motion = s->root_motion;
    f.results = s->results;
    f.events = s->events;
    f.event_counts = s->event_counts;
    f.max_events = MAX_EVENTS;
    for (uint32_t begin = 0; begin < CHARACTERS; begin += 7)
        api->mm_update_range(ctx, &f, begin, begin + 7 < CHARACTERS ? begin + 7 : CHARACTERS, 0);
    ages_cli_trace(env, s->poses, sizeof s->poses);
    ages_cli_trace(env, s->root_motion, sizeof s->root_motion);
    ages_cli_trace(env, s->results, sizeof s->results);
    ages_cli_trace(env, s->event_counts, sizeof s->event_counts);
    ages_cli_trace(env, s->events, sizeof s->events);

    ages_mm_candidate candidates[4];
    uint32_t count = 0;
    memset(candidates, 0, sizeof candidates);
    const int watched = (int)(env->frame % CHARACTERS);
    const ages_result r = api->mm_debug_candidates(ctx, s->characters[watched], candidates, 4, &count);
    if (r < 0) return r;
    /* A readback of the last search, not state: only comparable when one just ran. */
    if (s->results[watched].flags & AGES_MM_RESULT_SEARCHED) ages_cli_trace(env, candidates, sizeof candidates);

    for (int i = 0; i < CHARACTERS; ++i) {
        mover* m = &s->movers[i];
        const ages_vec3 step = rotate(m->facing, s->root_motion[i].pos);
        m->position = add(m->position, step);
        m->velocity = scale(step, 1.0f / dt);
        m->facing = multiply(m->facing, s->root_motion[i].rot);
    }
    return AGES_OK;
}

static ages_result update_inertializers(ages_cli_env* env, motion_state* s, float dt)
{
    const ages_motion_api* api = (const ages_motion_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    ages_inertialize_request requests[CHARACTERS];
    ages_transform world[CHARACTERS];
    uint32_t pose_offsets[CHARACTERS], blending[CHARACTERS];
    uint32_t request_count = 0;
    memset(requests, 0, sizeof requests);
    for (int i = 0; i < CHARACTERS; ++i) {
        /* The source pose jumps between two characters every 45 frames. */
        const uint32_t phase = (env->frame + (uint32_t)i * 3u) / 45u;
        const int source = (i + (int)(phase % 2u)) % CHARACTERS;
        memcpy(s->smoothed + i * BONES, s->poses + source * BONES, sizeof(ages_transform) * BONES);
        if (env->frame && (env->frame + (uint32_t)i * 3u) % 45u == 0) {
            ages_inertialize_request* q = &requests[request_count++];
            q->inst = s->inertializers[i];
            q->duration = -1.0f;
            q->space = i % 3;
            q->ease = -1;
        }
        world[i] = transform(s->movers[i].facing, s->movers[i].position);
        pose_offsets[i] = (uint32_t)i * BONES;
    }
    const ages_result r = api->inertialize_request(ctx, requests, request_count);
    if (r < 0) return r;
    ages_inertialize_frame f;
    memset(&f, 0, sizeof f);
    f.size = sizeof f;
    f.version = AGES_INERTIALIZE_FRAME_VERSION;
    f.dt = dt;
    f.instances = s->inertializers;
    f.instance_count = CHARACTERS;
    f.poses = s->smoothed;
    f.pose_offsets = pose_offsets;
    f.world_from_model = world;
    f.blending = blending;
    api->inertialize_range(ctx, &f, 0, CHARACTERS, 0);
    ages_cli_trace(env, s->smoothed, sizeof s->smoothed);
    ages_cli_trace(env, blending, sizeof blending);
    return AGES_OK;
}

static void update_warpers(ages_cli_env* env, motion_state* s, float dt)
{
    const ages_motion_api* api = (const ages_motion_api*)env->system.api;
    ages_warp_input inputs[WARPERS];
    ages_warp_target targets[WARPERS];
    ages_transform out[WARPERS];
    const ages_quat none = {0.0f, 0.0f, 0.0f, 1.0f};
    memset(inputs, 0, sizeof inputs);
    memset(targets, 0, sizeof targets);
    for (int i = 0; i < WARPERS; ++i) {
        /* 2 s of the walk, over and over, from the origin each time. */
        const uint32_t k = (env->frame + (uint32_t)i * 17u) % 120u;
        if (k == 0) {
            const ages_vec3 zero = {0.0f, 0.0f, 0.0f};
            s->warp_world[i] = transform(none, zero);
        }
        targets[i].name_id = ages_name_id("ledge");
        targets[i].flags = i % 2 ? AGES_WARP_TARGET_FOLLOW : 0u;
        targets[i].world = transform(axis_angle(env->space->up, 0.2f * (float)(i - 4)),
                                     local(env->space, 0.3f * (float)(i % 3 - 1), 0.0f, 2.0f + 0.2f * (float)i));
        inputs[i].world_from_model = s->warp_world[i];
        inputs[i].root_motion = transform(none, local(env->space, 0.0f, 0.0f, 1.5f * dt));
        inputs[i].clip = CLIP_ID + WARP_CLIP;
        inputs[i].prev_time = (float)k * dt;
        inputs[i].time = (float)(k + 1u) * dt;
        inputs[i].weight = 1.0f;
        inputs[i].play_rate = 1.0f;
        inputs[i].targets = &targets[i];
        inputs[i].target_count = 1;
    }
    ages_warp_frame f;
    memset(&f, 0, sizeof f);
    f.size = sizeof f;
    f.version = AGES_WARP_FRAME_VERSION;
    f.dt = dt;
    f.instances = s->warpers;
    f.instance_count = WARPERS;
    f.inputs = inputs;
    f.root_motion_out = out;
    memset(out, 0, sizeof out);
    api->warp_range(env->system.ctx, &f, 0, WARPERS, 0);
    for (int i = 0; i < WARPERS; ++i) {
        s->warp_world[i].pos = add(s->warp_world[i].pos, rotate(s->warp_world[i].rot, out[i].pos));
        s->warp_world[i].rot = multiply(s->warp_world[i].rot, out[i].rot);
    }
    ages_cli_trace(env, out, sizeof out);
    ages_cli_trace(env, s->warp_world, sizeof s->warp_world);
}

static void update_pose_warpers(ages_cli_env* env, motion_state* s, float dt)
{
    const ages_motion_api* api = (const ages_motion_api*)env->system.api;
    ages_pose_warp_input inputs[POSE_WARPERS];
    ages_transform roots[POSE_WARPERS];
    uint32_t pose_offsets[POSE_WARPERS];
    memset(inputs, 0, sizeof inputs);
    for (int i = 0; i < POSE_WARPERS; ++i) {
        float right, forward, turn;
        desired(env, i, &right, &forward, &turn);
        inputs[i].locomotion_velocity = local(env->space, right + 0.5f * (float)(i - 1), 0.0f, forward);
        inputs[i].root_motion_velocity = scale(s->root_motion[i].pos, 1.0f / dt);
        inputs[i].orientation_angle = 0.3f * sinf((float)env->frame * 0.05f);
        inputs[i].stride_scale = 1.0f + 0.4f * sinf((float)env->frame * 0.03f + (float)i);
        inputs[i].weight = 1.0f;
        inputs[i].mode = i % 2 ? AGES_POSE_WARP_MODE_GRAPH : AGES_POSE_WARP_MODE_MANUAL;
        roots[i] = s->root_motion[i];
        pose_offsets[i] = (uint32_t)i * BONES;
        memcpy(s->warped + i * BONES, s->smoothed + i * BONES, sizeof(ages_transform) * BONES);
    }
    ages_pose_warp_frame f;
    memset(&f, 0, sizeof f);
    f.size = sizeof f;
    f.version = AGES_POSE_WARP_FRAME_VERSION;
    f.dt = dt;
    f.instances = s->pose_warpers;
    f.instance_count = POSE_WARPERS;
    f.inputs = inputs;
    f.poses = s->warped;
    f.pose_offsets = pose_offsets;
    f.root_motion = roots;
    api->pose_warp_range(env->system.ctx, &f, 0, POSE_WARPERS, 0);
    ages_cli_trace(env, s->warped, sizeof s->warped);
    ages_cli_trace(env, roots, sizeof roots);
}

static ages_result frame(ages_cli_env* env, void* state)
{
    motion_state* s = (motion_state*)state;
    const ages_motion_api* api = (const ages_motion_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const float dt = 1.0f / 60.0f;
    ages_result r = update_characters(env, s, dt);
    if (r < 0) return r;
    r = update_inertializers(env, s, dt);
    if (r < 0) return r;
    update_warpers(env, s, dt);
    update_pose_warpers(env, s, dt);

    if (env->frame % 101 == 100) { /* handle reuse crosses swaps */
        const int i = (int)(env->frame / 101u) % CHARACTERS;
        r = api->mm_destroy(ctx, s->characters[i]);
        if (r < 0) return r;
        r = create_character(env, s, i);
        if (r < 0) return r;
        r = api->inertializer_destroy(ctx, s->inertializers[i]);
        if (r < 0) return r;
        r = create_inertializer(env, s, i);
        if (r < 0) return r;
        r = api->warper_destroy(ctx, s->warpers[i % WARPERS]);
        if (r < 0) return r;
        r = create_warper(env, s, i % WARPERS);
        if (r < 0) return r;
        r = api->pose_warper_destroy(ctx, s->pose_warpers[i % POSE_WARPERS]);
        if (r < 0) return r;
        r = create_pose_warper(env, s, i % POSE_WARPERS);
        if (r < 0) return r;
        ages_cli_trace(env, &s->characters[i].id, sizeof s->characters[i].id);
    }
    return AGES_OK;
}

static void teardown(ages_cli_env* env, void* state)
{
    motion_state* s = (motion_state*)state;
    (void)env;
    free(s->skeleton.data);
    free(s->schema.data);
    free(s->database.data);
    for (int c = 0; c < CLIPS; ++c) free(s->clips[c].data);
}

static const char* const kCompanions[] = {"anim", 0};

const ages_cli_scenario ages_cli_scenario_motion = {
    "motion", kCompanions, sizeof(motion_state), assets, setup, frame, teardown,
};
