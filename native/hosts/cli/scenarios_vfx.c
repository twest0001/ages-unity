/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Particle effects as a host drives them: two registered effects (a looping
 * fountain with curves and a burst of every spawn shape), instances that move,
 * stop, are killed, restarted, destroyed and recreated, and every batch
 * simulated on the CPU in split ranges. Plans and particle records, quantised to
 * 1e-3, go into the trace, so swaptest compares them with a run without swaps. */
#include <math.h>
#include <string.h>

#include "ages/ages_vfx.h"
#include "scenarios.h"

#define TRY(call)                       \
    do {                                \
        const ages_result r_ = (call);  \
        if (r_ < 0) return r_;          \
    } while (0)

#define VFX_INSTANCES 24u
#define VFX_MAX_PARTICLES 256u
#define VFX_MAX_EMITTERS 5u /* of any one effect */
#define VFX_BATCHES (VFX_INSTANCES * VFX_MAX_EMITTERS)
#define VFX_GROUPS (VFX_BATCHES * AGES_VFX_MAX_SPAWN_GROUPS)

typedef struct vfx_host {
    ages_vfx_world world;
    ages_vfx_instance instances[VFX_INSTANCES];
    uint32_t lcg;
} vfx_host;

static uint32_t next(vfx_host* h)
{
    h->lcg = h->lcg * 1664525u + 1013904223u;
    return h->lcg >> 16;
}

/* ---- effect assets ------------------------------------------------------- */

typedef struct vfx_blob {
    ages_vfx_effect_blob_header header; /* 48 */
    ages_vfx_emitter_desc emitters[VFX_MAX_EMITTERS];
    ages_vfx_burst bursts[VFX_MAX_EMITTERS * 2];
    uint8_t curves[2 * sizeof(ages_vfx_curve)];
} vfx_blob;

static ages_vfx_emitter_desc emitter(void)
{
    ages_vfx_emitter_desc d;
    uint32_t i;
    memset(&d, 0, sizeof(d));
    d.max_particles = VFX_MAX_PARTICLES;
    d.spawn_probability = 1.0f;
    d.loop_duration = 1.0f;
    d.lifetime_min = 0.5f;
    d.lifetime_max = 2.0f;
    d.mass_min = 0.5f;
    d.mass_max = 2.0f;
    for (i = 0; i < 4; ++i) {
        d.color_min[i] = 0.2f;
        d.color_max[i] = 1.0f;
    }
    for (i = 0; i < 2; ++i) {
        d.size_min[i] = 0.1f;
        d.size_max[i] = 0.4f;
    }
    for (i = 0; i < 3; ++i) d.mesh_scale_min[i] = d.mesh_scale_max[i] = 1.0f;
    d.gravity[2] = -9.81f;
    d.shape.axis[2] = 1.0f;
    d.cone_axis[2] = 1.0f;
    d.facing_axis[2] = 1.0f;
    d.color_curve = d.size_curve = d.size_speed_curve = d.mesh_scale_curve = AGES_VFX_NO_CURVE;
    d.sub_images_x = d.sub_images_y = 1;
    for (i = 0; i < 3; ++i) {
        d.bounds_min[i] = -5.0f;
        d.bounds_max[i] = 5.0f;
    }
    return d;
}

static uint32_t pack(vfx_blob* b, uint32_t emitters, uint32_t bursts, uint32_t curves)
{
    ages_vfx_effect_blob_header* h = &b->header;
    uint32_t at = 48u;
    uint32_t hash = 2166136261u, i;
    const uint8_t* bytes = (const uint8_t*)b;
    h->magic = AGES_VFX_BLOB_MAGIC;
    h->version = AGES_VFX_BLOB_VERSION;
    h->emitter_count = emitters;
    h->emitter_stride = (uint32_t)sizeof(ages_vfx_emitter_desc);
    h->burst_count = bursts;
    h->curve_count = curves;
    h->emitters_offset = at;
    at += emitters * (uint32_t)sizeof(ages_vfx_emitter_desc);
    h->bursts_offset = at;
    at = (at + bursts * (uint32_t)sizeof(ages_vfx_burst) + 15u) & ~15u;
    h->curves_offset = at;
    h->total_size = at + curves * (uint32_t)sizeof(ages_vfx_curve);
    for (i = 48u; i < h->total_size; ++i) hash = (hash ^ bytes[i]) * 16777619u;
    h->content_hash = hash;
    return h->total_size;
}

/* The arrays of vfx_blob are at their maximum sizes; move them to where the
 * header says they are. */
static ages_result send(const ages_loader_binding* target, uint32_t id, vfx_blob* b, uint32_t emitters,
                        uint32_t bursts, uint32_t curves)
{
    static vfx_blob out;
    uint8_t* bytes = (uint8_t*)&out;
    const ages_vfx_api* api = (const ages_vfx_api*)target->api;
    ages_cview view;
    uint32_t at = 48u;
    memset(&out, 0, sizeof(out));
    memcpy(bytes + at, b->emitters, emitters * sizeof(b->emitters[0]));
    at += emitters * (uint32_t)sizeof(b->emitters[0]);
    memcpy(bytes + at, b->bursts, bursts * sizeof(b->bursts[0]));
    at = (at + bursts * (uint32_t)sizeof(b->bursts[0]) + 15u) & ~15u;
    memcpy(bytes + at, b->curves, curves * sizeof(ages_vfx_curve));
    view.data = bytes;
    view.count = pack(&out, emitters, bursts, curves);
    view.stride = 1;
    view._pad0 = 0;
    return api->effect_register(target->ctx, id, &view);
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    static vfx_blob b;
    float curve[256];
    ages_vfx_burst burst;
    uint32_t i;
    (void)env;
    (void)state;

    /* 1: a fountain with colour and size curves, drag, wind and a flipbook. */
    memset(&b, 0, sizeof(b));
    b.emitters[0] = emitter();
    b.emitters[0].spawn_rate_min = 40.0f;
    b.emitters[0].spawn_rate_max = 80.0f;
    b.emitters[0].spawn_probability = 0.9f;
    b.emitters[0].flags = AGES_VFX_EMITTER_CONE_VELOCITY | AGES_VFX_EMITTER_UNIFORM_SIZE;
    b.emitters[0].cone_angle = 0.5f;
    b.emitters[0].cone_speed_min = 2.0f;
    b.emitters[0].cone_speed_max = 6.0f;
    b.emitters[0].cone_falloff = 0.5f;
    b.emitters[0].drag_min = 0.2f;
    b.emitters[0].drag_max = 1.0f;
    b.emitters[0].wind_scale = 1.0f;
    b.emitters[0].color_curve = 0;
    b.emitters[0].size_curve = 1;
    b.emitters[0].sub_images_x = b.emitters[0].sub_images_y = 4;
    b.emitters[0].flags |= AGES_VFX_EMITTER_RANDOM_START_FRAME;
    for (i = 0; i < 256; ++i) curve[i] = 1.0f - (float)(i / 4u) / 63.0f;
    memcpy(b.curves, curve, sizeof(curve));
    for (i = 0; i < 256; ++i) curve[i] = 0.5f + (float)(i / 4u) / 63.0f;
    memcpy(b.curves + sizeof(curve), curve, sizeof(curve));
    TRY(send(target, 1, &b, 1, 0, 2));

    /* 2: one burst emitter per spawn shape. */
    memset(&b, 0, sizeof(b));
    memset(&burst, 0, sizeof(burst));
    burst.count_min = 16;
    burst.count_max = 48;
    burst.probability = 0.8f;
    for (i = 0; i < VFX_MAX_EMITTERS; ++i) {
        ages_vfx_emitter_desc* d = &b.emitters[i];
        *d = emitter();
        d->loop_duration = 0.5f + 0.25f * (float)i;
        d->first_burst = i;
        d->burst_count = 1;
        d->shape.type = i; /* point .. ring */
        d->shape.flags = i & 1u ? AGES_VFX_SHAPE_SURFACE_ONLY : 0u;
        d->shape.size[0] = 1.0f;
        d->shape.size[1] = 0.5f;
        d->shape.size[2] = 0.75f;
        d->flags = AGES_VFX_EMITTER_POINT_VELOCITY;
        d->point_speed_min = 1.0f;
        d->point_speed_max = 3.0f;
        d->renderer = i & 1u ? AGES_VFX_RENDER_MESH : AGES_VFX_RENDER_SPRITE;
        d->mesh_rotation_rate_min[0] = -3.0f;
        d->mesh_rotation_rate_max[2] = 3.0f;
        d->rotation_rate_min = -1.0f;
        d->rotation_rate_max = 1.0f;
        b.bursts[i] = burst;
        b.bursts[i].time = 0.1f * (float)i;
    }
    return send(target, 2, &b, VFX_MAX_EMITTERS, VFX_MAX_EMITTERS, 0);
}

/* ---- the world ------------------------------------------------------------ */

static ages_transform place(uint32_t i, uint32_t frame)
{
    ages_transform t;
    const double angle = 0.01 * (double)frame + (double)i;
    memset(&t, 0, sizeof(t));
    t.rot.z = (float)sin(0.5 * angle);
    t.rot.w = (float)cos(0.5 * angle);
    t.pos.x = (float)(5.0 * (double)i + 2.0 * cos(angle));
    t.pos.y = (float)(2.0 * sin(angle));
    t.scale.x = t.scale.y = t.scale.z = 0.5f + 0.25f * (float)(i % 4u);
    return t;
}

static ages_result create(ages_cli_env* env, vfx_host* h, uint32_t i)
{
    const ages_vfx_api* api = (const ages_vfx_api*)env->system.api;
    ages_vfx_instance_desc d;
    memset(&d, 0, sizeof(d));
    d.size = sizeof(d);
    d.version = AGES_VFX_INSTANCE_DESC_VERSION;
    d.effect_id = 1u + (i & 1u);
    d.seed = next(h);
    d.transform = place(i, env->frame);
    d.wind[0] = 1.0f;
    return api->instance_create(env->system.ctx, h->world, &d, &h->instances[i]);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    vfx_host* h = (vfx_host*)state;
    const ages_vfx_api* api = (const ages_vfx_api*)env->system.api;
    ages_vfx_world_desc wd;
    uint32_t i;
    h->lcg = 4321u;
    memset(&wd, 0, sizeof(wd));
    wd.size = sizeof(wd);
    wd.version = AGES_VFX_WORLD_DESC_VERSION;
    TRY(api->world_create(env->system.ctx, &wd, &h->world));
    for (i = 0; i < VFX_INSTANCES; ++i) TRY(create(env, h, i));
    return AGES_OK;
}

static void trace_floats(ages_cli_env* env, const float* v, uint32_t count)
{
    uint32_t i;
    for (i = 0; i < count; ++i) {
        const int64_t q = (int64_t)llround((double)v[i] * 1000.0);
        ages_cli_trace(env, &q, sizeof(q));
    }
}

static ages_result frame_step(ages_cli_env* env, void* state)
{
    static ages_vfx_batch batches[VFX_BATCHES];
    static ages_vfx_spawn_group groups[VFX_GROUPS];
    static ages_vfx_batch_constants constants[VFX_BATCHES];
    static ages_vfx_particle particles[VFX_MAX_PARTICLES];
    static ages_vfx_instance_update updates[VFX_INSTANCES];
    vfx_host* h = (vfx_host*)state;
    const ages_vfx_api* api = (const ages_vfx_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const uint32_t frame = env->frame;
    ages_vfx_frame_input in;
    ages_vfx_frame_stats stats;
    uint32_t i;

    if (frame % 29u == 13u) {
        const uint32_t pick = next(h) % VFX_INSTANCES;
        TRY(api->instance_destroy(ctx, h->world, h->instances[pick]));
        TRY(create(env, h, pick));
    }
    if (frame % 17u == 5u) {
        const uint32_t pick = next(h) % VFX_INSTANCES;
        const uint32_t command = next(h) % 4u; /* play, stop, kill, restart */
        TRY(api->instance_play(ctx, h->world, h->instances[pick], command));
    }

    memset(updates, 0, sizeof(updates));
    for (i = 0; i < VFX_INSTANCES; ++i) {
        updates[i].instance = h->instances[i];
        updates[i].transform = place(i, frame);
        updates[i].mask = AGES_VFX_UPDATE_TRANSFORM | AGES_VFX_UPDATE_WIND;
        updates[i].wind[0] = (float)sin(0.02 * (double)frame);
    }
    TRY(api->instances_update(ctx, h->world, updates, VFX_INSTANCES));

    memset(&in, 0, sizeof(in));
    in.size = sizeof(in);
    in.version = AGES_VFX_FRAME_INPUT_VERSION;
    in.delta_time = frame % 101u == 100u ? 0.5f : 1.0f / 60.0f;
    in.frame_index = frame;
    memset(&stats, 0, sizeof(stats));
    stats.size = sizeof(stats);
    stats.version = AGES_VFX_FRAME_STATS_VERSION;
    TRY(api->world_step(ctx, h->world, &in, &stats));
    ages_cli_trace(env, &stats, sizeof(stats));
    if (stats.batch_count > VFX_BATCHES || stats.group_count > VFX_GROUPS) return AGES_ERR_INTERNAL;

    {
        const ages_view bv = {batches, VFX_BATCHES, sizeof(batches[0]), 0};
        const ages_view gv = {groups, VFX_GROUPS, sizeof(groups[0]), 0};
        const ages_view cv = {constants, VFX_BATCHES, sizeof(constants[0]), 0};
        TRY(api->world_batches(ctx, h->world, &bv, &gv, &cv));
    }
    for (i = 0; i < stats.batch_count; ++i) {
        const ages_vfx_batch* b = &batches[i];
        uint32_t at;
        ages_cli_trace(env, &b->instance.id, sizeof(b->instance.id));
        ages_cli_trace(env, &b->slot_count, sizeof(b->slot_count));
        trace_floats(env, b->bounds_min, 3);
        trace_floats(env, b->bounds_max, 3);
        for (at = 0; at < b->slot_count; at += 37u) {
            const uint32_t n = b->slot_count - at < 37u ? b->slot_count - at : 37u;
            const ages_view view = {particles, VFX_MAX_PARTICLES, sizeof(particles[0]), 0};
            uint32_t written = 0, k;
            TRY(api->batch_simulate(ctx, h->world, i, at, n, &view, &written));
            for (k = 0; k < written; ++k) {
                const ages_vfx_particle* p = &particles[k];
                ages_cli_trace(env, &p->id, sizeof(p->id));
                /* the 23 floats ahead of id, in order */
                trace_floats(env, (const float*)(const void*)p, 23);
            }
        }
    }
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_vfx = {
    "vfx", 0, sizeof(vfx_host), assets, setup, frame_step, 0,
};
