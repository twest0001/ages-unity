/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* 500 agents wander a block of streets while a viewer circles it, so levels of
 * detail change; a gated piece of the loop opens and closes. */
#include <stdlib.h>
#include <string.h>

#include "ages/ages_crowd.h"
#include "scenarios.h"

#define AGENTS 500u
#define GRAPH_ID 1u
#define TYPE_ID 7u
#define LANES 6u /* three shapes of two lanes */

typedef struct crowd_state {
    ages_crowd_world world;
    ages_crowd_agent agents[AGENTS];
} crowd_state;

typedef struct buffer {
    uint8_t* data;
    uint64_t size;
} buffer;

static ages_result AGES_CALL append(void* user, const void* data, uint64_t size)
{
    buffer* b = (buffer*)user;
    uint8_t* bigger = (uint8_t*)realloc(b->data, (size_t)(b->size + size));
    if (!bigger) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(bigger + b->size, data, (size_t)size);
    b->data = bigger;
    b->size += size;
    return AGES_OK;
}

/* x = right, y = forward, in metres. */
static ages_vec3 at(const ages_space* s, float x, float y, float height)
{
    const float u = 1.0f / s->meters_per_unit;
    ages_vec3 v;
    v.x = (s->right.x * x + s->forward.x * y + s->up.x * height) * u;
    v.y = (s->right.y * x + s->forward.y * y + s->up.y * height) * u;
    v.z = (s->right.z * x + s->forward.z * y + s->up.z * height) * u;
    return v;
}

/* A loop in three pieces joined in straight lines. */
static ages_result register_graph(const ages_space* space, const ages_crowd_api* api, ages_plugin_ctx* ctx)
{
    static const float xy[10][2] = {
        { -20, 0 }, { -20, 20 }, { 20, 20 }, { 20, 5 },    /* north */
        { 20, 5 },  { 20, -5 },                            /* crossing */
        { 20, -5 }, { 20, -20 }, { -20, -20 }, { -20, 0 }, /* south */
    };
    const float u = 1.0f / space->meters_per_unit;
    ages_crowd_lane_desc lanes[2];
    ages_crowd_lane_profile profile = { 0, 2 };
    ages_crowd_shape shapes[3] = {
        { AGES_CROWD_SHAPE_SPLINE, 0, 0, 4, 0, 0 },
        { AGES_CROWD_SHAPE_SPLINE, 0, 4, 2, 0, 0 },
        { AGES_CROWD_SHAPE_SPLINE, 0, 6, 4, 0, 0 },
    };
    ages_crowd_shape_point points[10];
    ages_crowd_graph_desc desc;
    buffer blob = { 0, 0 };
    ages_writer writer;
    ages_result r;
    uint32_t i;

    for (i = 0; i < 2; ++i) {
        lanes[i].width = 1.5f * u;
        lanes[i].direction = i ? AGES_CROWD_LANE_BACKWARD : AGES_CROWD_LANE_FORWARD;
        lanes[i].tags = 1;
    }
    memset(points, 0, sizeof(points));
    for (i = 0; i < 10; ++i) {
        points[i].position = at(space, xy[i][0], xy[i][1], 0);
        points[i].type = AGES_CROWD_POINT_SHARP;
        points[i].profile = AGES_CROWD_NO_LANE;
    }
    memset(&desc, 0, sizeof(desc));
    desc.size = sizeof(desc);
    desc.version = AGES_CROWD_GRAPH_DESC_VERSION;
    desc.lanes = lanes;
    desc.profiles = &profile;
    desc.shapes = shapes;
    desc.points = points;
    desc.lane_count = 2;
    desc.profile_count = 1;
    desc.shape_count = 3;
    desc.point_count = 10;
    writer.user = &blob;
    writer.write = append;
    r = api->graph_build(ctx, &desc, &writer);
    if (r >= 0) r = api->graph_register(ctx, GRAPH_ID, blob.data, blob.size);
    free(blob.data);
    return r;
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    const ages_crowd_api* api = (const ages_crowd_api*)target->api;
    ages_crowd_agent_type type;
    ages_result r;
    (void)state;
    r = register_graph(env->space, api, target->ctx);
    if (r >= 0) r = api->default_agent_type(target->ctx, &type);
    if (r < 0) return r;
    type.flags |= AGES_CROWD_TYPE_LANE_EVENTS;
    return api->agent_type_register(target->ctx, TYPE_ID, &type);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    crowd_state* s = (crowd_state*)state;
    const ages_crowd_api* api = (const ages_crowd_api*)env->system.api;
    ages_crowd_world_desc world;
    ages_crowd_agent_desc* descs;
    ages_result r;
    uint32_t i;

    memset(&world, 0, sizeof(world));
    world.size = sizeof(world);
    world.version = AGES_CROWD_WORLD_DESC_VERSION;
    world.graph_id = GRAPH_ID;
    world.seed = 99;
    world.agent_capacity = AGENTS;
    r = api->world_create(env->system.ctx, &world, &s->world);
    if (r < 0) return r;

    descs = (ages_crowd_agent_desc*)calloc(AGENTS, sizeof(*descs));
    if (!descs) return AGES_ERR_OUT_OF_MEMORY;
    for (i = 0; i < AGENTS; ++i) {
        descs[i].type_id = TYPE_ID;
        descs[i].user = i;
        descs[i].lane = i % LANES;
        descs[i].distance = (float)((i * 13u) % 90u) / env->space->meters_per_unit;
        descs[i].goal.kind = AGES_CROWD_GOAL_WANDER;
    }
    r = api->agents_create(env->system.ctx, s->world, descs, AGENTS, s->agents);
    free(descs);
    return r;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    crowd_state* s = (crowd_state*)state;
    const ages_crowd_api* api = (const ages_crowd_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    ages_crowd_viewer viewer;
    ages_crowd_event events[64];
    ages_crowd_agent_state states[50];
    const uint32_t gate[2] = { 2, 3 }; /* the crossing's lanes */
    uint32_t count = 0, i;
    ages_result r = AGES_OK;
    /* A square tour of the block, without needing sin and cos. */
    const float t = (float)(env->frame % 600u) / 600.0f * 4.0f;
    const float k = t - (float)(int)t;
    const int side = (int)t;
    const float x = side == 0 ? -30 + 60 * k : side == 1 ? 30 : side == 2 ? 30 - 60 * k : -30;
    const float y = side == 0 ? 30 : side == 1 ? 30 - 60 * k : side == 2 ? -30 : -30 + 60 * k;

    memset(&viewer, 0, sizeof(viewer));
    viewer.position = at(env->space, x, y, 3);
    viewer.forward = env->space->forward;
    viewer.up = env->space->up;
    viewer.half_fov_x = 0.7f;
    viewer.half_fov_y = 0.5f;

    if (env->frame % 150u == 0) r = api->lanes_set_open(ctx, s->world, gate, 2, (env->frame / 150u) % 2u == 0);
    if (r >= 0) r = api->step(ctx, s->world, 1.0f / 30.0f, &viewer, 1);
    while (r >= 0) {
        r = api->events_drain(ctx, s->world, events, 64, &count);
        if (r < 0 || count == 0) break;
        ages_cli_trace(env, events, count * sizeof(events[0]));
    }
    for (i = 0; r >= 0 && i < AGENTS; i += 50) {
        r = api->agents_get(ctx, s->world, s->agents + i, 50, states);
        if (r >= 0) ages_cli_trace(env, states, sizeof(states));
    }
    return r;
}

const ages_cli_scenario ages_cli_scenario_crowd = {
    "crowd", 0, sizeof(crowd_state), assets, setup, frame, 0,
};
