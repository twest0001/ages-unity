/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* nav: 32 agents cross a square of ground, back and forth, while the host moves
 * them with the velocities the library asks for.
 *
 * The body is behind AGES_NAV_SCENARIOS because nav has no library yet and
 * ages_nav.h has never been compiled; every scenarios_*.c is built into
 * ages_host_cli. Remove the guard once check_nav_headers.sh passes. */
#include <stddef.h>
#include "scenarios.h"

#ifdef AGES_NAV_SCENARIOS

#include <string.h>

#include "ages/ages_nav.h"

#define AGENTS 32
#define HALF 20.0
#define DT (1.0f / 60.0f)
#define TRY(x)                      \
    do {                            \
        const ages_result r_ = (x); \
        if (r_ < 0) return r_;      \
    } while (0)

typedef struct nav_host {
    ages_nav_world world;
    ages_nav_agent_state agents[AGENTS];
    uint32_t leg;
} nav_host;

static ages_vec3 at(const ages_space* s, double forward, double right, double up)
{
    const double k = 1.0 / (double)s->meters_per_unit;
    ages_vec3 v;
    v.x = (float)((forward * s->forward.x + right * s->right.x + up * s->up.x) * k);
    v.y = (float)((forward * s->forward.y + right * s->right.y + up * s->up.y) * k);
    v.z = (float)((forward * s->forward.z + right * s->right.z + up * s->up.z) * k);
    return v;
}

static ages_cview view_of(const void* data, uint64_t count, uint32_t stride)
{
    ages_cview v;
    memset(&v, 0, sizeof v);
    v.data = data;
    v.count = count;
    v.stride = stride;
    return v;
}

static ages_result build_ground(ages_cli_env* env, const ages_nav_api* api, ages_nav_world world)
{
    ages_plugin_ctx* ctx = env->system.ctx;
    const ages_space* s = env->space;
    ages_vec3 v[4];
    v[0] = at(s, -HALF, -HALF, 0);
    v[1] = at(s, HALF, -HALF, 0);
    v[2] = at(s, HALF, HALF, 0);
    v[3] = at(s, -HALF, HALF, 0);
    uint32_t idx[6] = { 0, 1, 2, 0, 2, 3 };
    /* The front normal is taken on raw host numbers: pick the winding that points up. */
    const ages_vec3 a = { v[1].x - v[0].x, v[1].y - v[0].y, v[1].z - v[0].z };
    const ages_vec3 b = { v[2].x - v[0].x, v[2].y - v[0].y, v[2].z - v[0].z };
    const double up = (double)(a.y * b.z - a.z * b.y) * s->up.x + (double)(a.z * b.x - a.x * b.z) * s->up.y +
                      (double)(a.x * b.y - a.y * b.x) * s->up.z;
    if (up < 0) {
        idx[1] = 2; idx[2] = 1;
        idx[4] = 3; idx[5] = 2;
    }
    ages_nav_geometry g;
    memset(&g, 0, sizeof g);
    g.size = sizeof g;
    g.version = AGES_NAV_STRUCT_VERSION;
    g.vertices = view_of(v, 4, sizeof v[0]);
    g.indices = view_of(idx, 6, sizeof idx[0]);
    g.areas.stride = sizeof(uint32_t);
    g.volumes.stride = sizeof(ages_nav_area_volume);

    ages_vec3 lo = at(s, -HALF, -HALF, -1), hi = at(s, HALF, HALF, 3);
    float* l = &lo.x;
    float* h = &hi.x;
    for (int i = 0; i < 3; ++i)
        if (l[i] > h[i]) { const float t = l[i]; l[i] = h[i]; h[i] = t; }

    ages_nav_tile_coord tiles[256];
    ages_view out;
    memset(&out, 0, sizeof out);
    out.data = tiles;
    out.count = 256;
    out.stride = sizeof tiles[0];
    uint32_t count = 0;
    TRY(api->tiles_in_bounds(ctx, world, &lo, &hi, out, &count));

    ages_nav_build_desc desc;
    memset(&desc, 0, sizeof desc);
    desc.size = sizeof desc;
    desc.version = AGES_NAV_STRUCT_VERSION;
    desc.world = world;
    desc.geometry = &g;
    desc.tiles = view_of(tiles, count, sizeof tiles[0]);
    ages_nav_build build;
    uint32_t jobs = 0;
    TRY(api->build_begin(ctx, &desc, &build, &jobs));
    ages_result worst = AGES_OK;
    for (uint32_t i = 0; i < jobs; ++i) {
        const ages_result r = api->build_range(ctx, build, i, i + 1, 0);
        if (r < 0) worst = r;
    }
    ages_nav_build_result result;
    memset(&result, 0, sizeof result);
    result.size = sizeof result;
    result.version = AGES_NAV_STRUCT_VERSION;
    TRY(api->build_end(ctx, build, &result));
    return worst;
}

static ages_result send(ages_cli_env* env, const ages_nav_api* api, nav_host* h)
{
    ages_nav_move moves[AGENTS];
    memset(moves, 0, sizeof moves);
    for (int i = 0; i < AGENTS; ++i) {
        const double side = ((i < AGENTS / 2) == ((h->leg & 1u) == 0)) ? 15.0 : -15.0;
        moves[i].agent = h->agents[i].agent;
        moves[i].goal = at(env->space, side, (i % (AGENTS / 2)) * 1.5 - 11.0, 0);
        moves[i].flags = AGES_NAV_MOVE_STOP_AT_GOAL | AGES_NAV_MOVE_ALLOW_PARTIAL;
        moves[i].acceptance_radius_m = 0.2f;
    }
    return api->agents_move(env->system.ctx, h->world, view_of(moves, AGENTS, sizeof moves[0]));
}

static ages_result setup(ages_cli_env* env, void* state)
{
    nav_host* h = (nav_host*)state;
    const ages_nav_api* api = (const ages_nav_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;

    ages_nav_world_desc wd;
    memset(&wd, 0, sizeof wd);
    wd.size = sizeof wd;
    wd.version = AGES_NAV_STRUCT_VERSION;
    TRY(api->settings_default(ctx, &wd.settings));
    wd.max_tiles = 256;
    wd.max_polys_per_tile = 4096;
    wd.max_agents = AGENTS;
    wd.max_links = 8;
    TRY(api->world_create(ctx, &wd, &h->world));
    TRY(build_ground(env, api, h->world));

    ages_nav_agent_params p;
    TRY(api->agent_params_default(ctx, &p));
    p.radius_m = 0.35f;
    for (int i = 0; i < AGENTS; ++i) {
        const ages_vec3 position =
            at(env->space, i < AGENTS / 2 ? -15.0 : 15.0, (i % (AGENTS / 2)) * 1.5 - 11.0, 0);
        TRY(api->agent_add(ctx, h->world, &p, &position, &h->agents[i].agent));
        h->agents[i].position = position;
    }
    return send(env, api, h);
}

static ages_result frame(ages_cli_env* env, void* state)
{
    nav_host* h = (nav_host*)state;
    const ages_nav_api* api = (const ages_nav_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;

    if (env->frame % 900 == 899) {
        ++h->leg;
        TRY(send(env, api, h));
    }
    ages_nav_frame f;
    memset(&f, 0, sizeof f);
    f.size = sizeof f;
    f.version = AGES_NAV_STRUCT_VERSION;
    f.dt = DT;
    f.max_path_requests = 8;
    uint32_t jobs = 0;
    TRY(api->update_begin(ctx, h->world, &f, view_of(h->agents, AGENTS, sizeof h->agents[0]), &jobs));
    for (uint32_t i = 0; i < jobs; i += 8)
        TRY(api->update_range(ctx, h->world, i, i + 8 < jobs ? i + 8 : jobs, 0));

    ages_nav_agent_output outputs[AGENTS];
    ages_nav_event events[AGENTS * AGES_NAV_MAX_EVENTS_PER_AGENT];
    ages_view ov, ev;
    memset(&ov, 0, sizeof ov);
    memset(&ev, 0, sizeof ev);
    ov.data = outputs;
    ov.count = AGENTS;
    ov.stride = sizeof outputs[0];
    ev.data = events;
    ev.count = AGENTS * AGES_NAV_MAX_EVENTS_PER_AGENT;
    ev.stride = sizeof events[0];
    ages_nav_frame_result r;
    memset(&r, 0, sizeof r);
    r.size = sizeof r;
    r.version = AGES_NAV_STRUCT_VERSION;
    TRY(api->update_end(ctx, h->world, ov, ev, &r));

    for (uint32_t k = 0; k < r.outputs_written; ++k) {
        for (int i = 0; i < AGENTS; ++i) {
            ages_nav_agent_state* a = &h->agents[i];
            if (a->agent.id != outputs[k].agent.id) continue;
            a->velocity = outputs[k].desired_velocity;
            a->position.x += a->velocity.x * DT;
            a->position.y += a->velocity.y * DT;
            a->position.z += a->velocity.z * DT;
        }
    }
    ages_cli_trace(env, h->agents, sizeof h->agents);
    for (uint32_t k = 0; k < r.events_written; ++k) ages_cli_trace(env, &events[k].type, sizeof events[k].type);
    return AGES_OK;
}

#else /* !AGES_NAV_SCENARIOS */

typedef struct nav_host {
    uint32_t unused;
} nav_host;

static ages_result setup(ages_cli_env* env, void* state)
{
    (void)env;
    (void)state;
    return AGES_ERR_UNSUPPORTED;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    (void)env;
    (void)state;
    return AGES_ERR_UNSUPPORTED;
}

#endif

const ages_cli_scenario ages_cli_scenario_nav = {
    "nav", NULL, sizeof(nav_host), NULL, setup, frame, NULL,
};
