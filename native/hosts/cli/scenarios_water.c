/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Water as a host drives it: a lake with waves over a baked ground and 64 boxes
 * on four pontoons each, integrated by the host. Forces, torques, samples and the
 * box states are folded into the trace; floaters are replaced now and then so
 * that pool holes cross the swaps.
 *
 * `ages_host_cli swaptest water <libA> <libB> --frames 2000 --every 50` */
#include <math.h>
#include <string.h>

#include "ages/ages_water.h"
#include "scenarios.h"

#define WATER_BOXES 64
#define WATER_TERRAIN_ID 1u
#define WATER_DT (1.0f / 60.0f)

#define TRY(call)                    \
    do {                             \
        const ages_result r_ = call; \
        if (r_ < 0) return r_;       \
    } while (0)

typedef struct water_box {
    ages_water_floater floater;
    ages_vec3 position, velocity;
} water_box;

typedef struct water_host {
    ages_water_world world;
    ages_water_waves waves;
    ages_water_body lake;
    water_box boxes[WATER_BOXES];
} water_host;

/* Scene (forward, right, up) metres -> host units. */
static ages_vec3 scene(const ages_space* s, double forward, double right, double up)
{
    const double k = 1.0 / (double)s->meters_per_unit;
    ages_vec3 v;
    v.x = (float)((forward * s->forward.x + right * s->right.x + up * s->up.x) * k);
    v.y = (float)((forward * s->forward.y + right * s->right.y + up * s->up.y) * k);
    v.z = (float)((forward * s->forward.z + right * s->right.z + up * s->up.z) * k);
    return v;
}

/* The ground is the host's: every new image gets it before its state. */
static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    const ages_water_api* api = (const ages_water_api*)target->api;
    const float k = 1.0f / env->space->meters_per_unit;
    float heights[9];
    ages_water_terrain_desc t;
    (void)state;
    for (int i = 0; i < 9; ++i) heights[i] = (-2.0f - (float)i) * k;
    memset(&t, 0, sizeof(t));
    t.size = sizeof(t);
    t.version = AGES_WATER_TERRAIN_DESC_VERSION;
    t.columns = 3;
    t.rows = 3;
    t.origin = scene(env->space, -60, -60, 0);
    t.spacing = 60.0f * k;
    t.heights = heights;
    return api->terrain_register(target->ctx, WATER_TERRAIN_ID, &t);
}

static ages_result add_box(ages_cli_env* env, water_host* h, uint32_t i)
{
    const ages_water_api* api = (const ages_water_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    ages_water_pontoon pontoons[4];
    ages_water_floater_desc d;
    memset(pontoons, 0, sizeof(pontoons));
    for (int k = 0; k < 4; ++k) {
        pontoons[k].position = scene(env->space, k & 1 ? 0.5 : -0.5, k & 2 ? 0.5 : -0.5, 0);
        pontoons[k].radius = 0.6f / env->space->meters_per_unit;
    }
    memset(&d, 0, sizeof(d));
    d.size = sizeof(d);
    d.version = AGES_WATER_FLOATER_DESC_VERSION;
    d.mode = AGES_WATER_FLOATER_PONTOONS;
    d.pontoon_count = 4;
    d.pontoons = pontoons;
    d.buoyancy.size = sizeof(d.buoyancy);
    d.buoyancy.version = AGES_WATER_BUOYANCY_VERSION;
    TRY(api->default_buoyancy(ctx, &d.buoyancy));
    d.buoyancy.flags |= AGES_WATER_FLOAT_DRAG;
    TRY(api->floater_create(ctx, h->world, &d, &h->boxes[i].floater));
    h->boxes[i].position = scene(env->space, (double)(i % 8u) * 4.0 - 14.0, (double)(i / 8u) * 4.0 - 14.0,
                                 1.0 + (double)(i % 5u) * 0.3);
    memset(&h->boxes[i].velocity, 0, sizeof(h->boxes[i].velocity));
    return AGES_OK;
}

static ages_result setup(ages_cli_env* env, void* state)
{
    water_host* h = (water_host*)state;
    const ages_water_api* api = (const ages_water_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;

    ages_water_world_desc wd;
    memset(&wd, 0, sizeof(wd));
    wd.size = sizeof(wd);
    wd.version = AGES_WATER_WORLD_DESC_VERSION;
    TRY(api->default_world(ctx, &wd));
    TRY(api->world_create(ctx, &wd, &h->world));

    ages_water_wave_gen gen;
    memset(&gen, 0, sizeof(gen));
    gen.size = sizeof(gen);
    gen.version = AGES_WATER_WAVE_GEN_VERSION;
    TRY(api->default_wave_gen(ctx, &gen));
    gen.seed = 5;
    TRY(api->waves_create_generated(ctx, &gen, &h->waves));

    ages_water_spline_point points[4];
    memset(points, 0, sizeof(points));
    points[0].position = scene(env->space, -50, -50, 0);
    points[1].position = scene(env->space, -50, 50, 0);
    points[2].position = scene(env->space, 50, 50, 0);
    points[3].position = scene(env->space, 50, -50, 0);
    ages_water_body_desc bd;
    memset(&bd, 0, sizeof(bd));
    bd.size = sizeof(bd);
    bd.version = AGES_WATER_BODY_DESC_VERSION;
    TRY(api->default_body(ctx, AGES_WATER_BODY_LAKE, &bd));
    bd.points = points;
    bd.point_count = 4;
    bd.waves = h->waves;
    bd.terrain_id = WATER_TERRAIN_ID;
    TRY(api->body_create(ctx, h->world, &bd, &h->lake));

    for (uint32_t i = 0; i < WATER_BOXES; ++i) TRY(add_box(env, h, i));
    return AGES_OK;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    water_host* h = (water_host*)state;
    const ages_water_api* api = (const ages_water_api*)env->system.api;
    const ages_space* space = env->space;
    ages_plugin_ctx* ctx = env->system.ctx;
    const double time = (double)env->frame * (double)WATER_DT;
    const float gravity = 9.8f / space->meters_per_unit;

    if (env->frame % 90u == 45u) {
        const uint32_t i = (env->frame / 90u) % WATER_BOXES;
        TRY(api->floater_destroy(ctx, h->world, h->boxes[i].floater));
        TRY(add_box(env, h, i));
    }

    ages_water_floater_state states[WATER_BOXES];
    ages_water_floater_result results[WATER_BOXES];
    memset(states, 0, sizeof(states));
    memset(results, 0, sizeof(results));
    for (uint32_t i = 0; i < WATER_BOXES; ++i) {
        ages_water_floater_state* s = &states[i];
        const float inertia = 40.0f / (space->meters_per_unit * space->meters_per_unit);
        s->floater = h->boxes[i].floater;
        s->rotation.w = 1.0f;
        s->position = h->boxes[i].position;
        s->center_of_mass = s->position;
        s->linear_velocity = h->boxes[i].velocity;
        s->mass_kg = 250.0f;
        s->inertia.x = s->inertia.y = s->inertia.z = inertia;
    }
    TRY(api->step_begin(ctx, h->world, time, WATER_DT, states, WATER_BOXES));
    TRY(api->step_range(ctx, h->world, 0, WATER_BOXES, results));
    TRY(api->step_end(ctx, h->world));
    ages_cli_trace(env, results, sizeof(results));

    for (uint32_t i = 0; i < WATER_BOXES; ++i) {
        water_box* b = &h->boxes[i];
        const ages_water_floater_result* r = &results[i];
        const float inv = 1.0f / states[i].mass_kg;
        b->velocity.x += (r->force.x * inv + r->accel.x - gravity * space->up.x) * WATER_DT;
        b->velocity.y += (r->force.y * inv + r->accel.y - gravity * space->up.y) * WATER_DT;
        b->velocity.z += (r->force.z * inv + r->accel.z - gravity * space->up.z) * WATER_DT;
        b->position.x += b->velocity.x * WATER_DT;
        b->position.y += b->velocity.y * WATER_DT;
        b->position.z += b->velocity.z * WATER_DT;
    }

    ages_vec3 probes[8];
    ages_water_sample samples[8];
    for (uint32_t i = 0; i < 8; ++i) probes[i] = scene(space, 7.0 * (double)i - 25.0, 3.0 * (double)i, -0.5);
    memset(samples, 0, sizeof(samples));
    TRY(api->query(ctx, h->world, time, probes, 8, AGES_WATER_QUERY_WAVES, samples));
    ages_cli_trace(env, samples, sizeof(samples));
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_water = {"water", NULL, sizeof(water_host), assets, setup, frame, NULL};
