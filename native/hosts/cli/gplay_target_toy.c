/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* The targeting part of the gplay scenario: a toy collision host (spheres,
 * brute force) answering overlap and ray jobs, with requests left in flight
 * across swaps. */
#include <string.h>

#include "scenarios_gplay.h"
#include "systems/gplay/cli/gplay_assets.h"

#define PRESET_AREA 10u
#define PRESET_TRACE 11u
#define BODIES 24u
#define LIVE 8u
#define SOURCE 1000u

typedef struct toy_state {
    ages_gplay_target_request requests[LIVE];
} toy_state;

static const ages_gplay_api* api_of(const ages_loader_binding* b) { return (const ages_gplay_api*)b->api; }

static float dot3(ages_vec3 a, ages_vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static ages_vec3 sub3(ages_vec3 a, ages_vec3 b)
{
    const ages_vec3 r = {a.x - b.x, a.y - b.y, a.z - b.z};
    return r;
}

/* Bodies drift on a grid, a function of the frame so swaps see the same world. */
static ages_vec3 body_at(uint32_t i, uint32_t frame)
{
    const ages_vec3 p = {(float)((i * 5u + frame / 3u) % 17u) - 8.0f, (float)((i * 7u) % 11u) - 5.0f,
                         (float)(i % 3u) * 0.5f};
    return p;
}

static ages_result start(ages_cli_env* env, ages_gplay_world world, ages_gplay_target_request* out)
{
    ages_gplay_target_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_GPLAY_TARGET_DESC_VERSION;
    d.preset_id = (env->frame % 2u) ? PRESET_AREA : PRESET_TRACE;
    d.source = SOURCE;
    d.source_transform.rot.w = 1.0f;
    d.source_transform.pos.x = (float)(env->frame % 5u) - 2.0f;
    d.aim.w = 1.0f;
    return api_of(&env->system)->target_start(env->system.ctx, world, &d, out);
}

static uint32_t answer(const ages_gplay_target_job* job, uint32_t frame, ages_gplay_target_hit* hits)
{
    uint32_t n = 0;
    const ages_vec3 d = sub3(job->end, job->start);
    const float length_sq = dot3(d, d);
    for (uint32_t i = 0; i < BODIES; ++i) {
        const ages_vec3 p = body_at(i, frame);
        const ages_vec3 to = sub3(p, job->start);
        float along = 0.0f;
        if (job->kind == AGES_GPLAY_JOB_RAYCAST) {
            if (length_sq <= 0.0f) continue;
            along = dot3(to, d) / length_sq;
            if (along < 0.0f || along > 1.0f) continue;
            const ages_vec3 near_point = {job->start.x + d.x * along, job->start.y + d.y * along,
                                          job->start.z + d.z * along};
            const ages_vec3 off = sub3(p, near_point);
            if (dot3(off, off) > 1.5f * 1.5f) continue;
        } else if (dot3(to, to) > job->radius * job->radius) {
            continue;
        }
        memset(&hits[n], 0, sizeof hits[n]);
        hits[n].entity = i + 1u;
        hits[n].point = p;
        hits[n].distance = along;
        hits[n].entity_location = p;
        ++n;
    }
    return n;
}

ages_result gplay_scenario_target(ages_cli_env* env, const ages_loader_binding* system, ages_gplay_world world,
                                  uint32_t phase, void* part_state)
{
    toy_state* s = (toy_state*)part_state;
    const ages_gplay_api* api = api_of(system);
    ages_result r = AGES_OK;
    if (phase == GPLAY_PART_ASSETS) {
        uint32_t blob[128];
        ages_cview view = {blob, 0, 1, 0};
        view.count = gplay_cli_preset_area(blob, sizeof blob);
        r = api->asset_register(system->ctx, PRESET_AREA, view);
        if (r < 0) return r;
        view.count = gplay_cli_preset_trace(blob, sizeof blob);
        return api->asset_register(system->ctx, PRESET_TRACE, view);
    }
    if (phase != GPLAY_PART_FRAME) return AGES_OK;

    /* Replace one request a frame, reading its results first. */
    const uint32_t slot = env->frame % LIVE;
    if (s->requests[slot].id) {
        ages_gplay_target_hit hits[BODIES];
        uint32_t n = 0;
        r = api->target_results(system->ctx, world, s->requests[slot], hits, BODIES, &n);
        if (r < 0) return r;
        for (uint32_t i = 0; i < n; ++i) {
            ages_cli_trace(env, &hits[i].entity, sizeof hits[i].entity);
            ages_cli_trace(env, &hits[i].score, sizeof hits[i].score);
        }
        r = api->target_release(system->ctx, world, s->requests[slot]);
        if (r < 0) return r;
    }
    r = start(env, world, &s->requests[slot]);
    if (r < 0) return r;

    /* One round a frame, so requests are part-way done at frame boundaries. */
    ages_gplay_target_job jobs[LIVE];
    uint32_t total = 0, written = 0;
    r = api->target_count(system->ctx, world, &total);
    if (r < 0 || total > LIVE) return r < 0 ? r : AGES_ERR_INTERNAL;
    const ages_view view = {jobs, LIVE, sizeof jobs[0], 0};
    r = api->target_step_range(system->ctx, world, 0, total, &view, &written);
    if (r < 0) return r;
    for (uint32_t i = 0; i < written; ++i) {
        ages_gplay_target_hit hits[BODIES];
        ages_gplay_target_reply reply;
        memset(&reply, 0, sizeof reply);
        reply.request = jobs[i].request;
        reply.task_index = jobs[i].task_index;
        reply.count = answer(&jobs[i], env->frame, hits);
        reply.hits = hits;
        r = api->target_resolve(system->ctx, world, &reply, 1);
        if (r < 0) return r;
    }
    return AGES_OK;
}
