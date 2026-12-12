/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* A 2 x 2 component terrain: brush strokes, level selection, a draw list,
 * surface queries, grass streaming and foliage culling. Asset data lives in the host and is registered
 * again on every new image. */
#include "ages/ages_terrain.h"
#include "scenarios.h"

#define SIDE 31
#define SAMPLES (SIDE * SIDE)
#define ASSET 7u

typedef struct terrain_state {
    ages_terrain_inst terrain;
    ages_terrain_view view;
    ages_terrain_foliage_set foliage;
    uint16_t heights[SAMPLES];
    uint32_t lcg;
} terrain_state;

/* origin-relative (right, forward, up) in the host's axes */
static ages_vec3 point(const ages_space* s, float r, float f, float u)
{
    ages_vec3 v;
    v.x = r * s->right.x + f * s->forward.x + u * s->up.x;
    v.y = r * s->right.y + f * s->forward.y + u * s->up.y;
    v.z = r * s->right.z + f * s->forward.z + u * s->up.z;
    return v;
}

static float roll(terrain_state* s, float limit)
{
    s->lcg = s->lcg * 1664525u + 1013904223u;
    return (float)(s->lcg >> 16) * (limit / 65536.0f);
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    terrain_state* s = (terrain_state*)state;
    const ages_terrain_api* api = (const ages_terrain_api*)target->api;
    ages_terrain_asset_desc a = {0};
    (void)env;
    for (uint32_t i = 0; i < SAMPLES; ++i) s->heights[i] = (uint16_t)(32768u + (i % SIDE) * 16u + (i / SIDE) * 8u);
    a.size = sizeof a;
    a.version = AGES_TERRAIN_ASSET_DESC_VERSION;
    a.layout.components_x = a.layout.components_y = 2;
    a.layout.subsections = 1;
    a.layout.subsection_verts = 16;
    a.layout.spacing_right = a.layout.spacing_forward = 1.0f;
    a.layout.height_step = 1.0f / 64.0f;
    a.layer_count = 2;
    a.heights.data = s->heights;
    a.heights.count = SAMPLES;
    a.heights.stride = 2;
    return api->asset_register(target->ctx, ASSET, &a);
}

/* One grass variety, and a foliage set simulated and placed once. */
static ages_result vegetation(ages_cli_env* env, terrain_state* s)
{
    const ages_terrain_api* api = (const ages_terrain_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    ages_terrain_grass_variety grass;
    ages_terrain_foliage_type_desc type;
    ages_terrain_foliage_sim_desc sim = {0};
    ages_terrain_foliage_region region = {0};
    ages_terrain_foliage_seed seeds[2048];
    ages_terrain_foliage_instance placed[1024];
    ages_view out;
    ages_cview in;
    uint32_t seed_count = 0, count = 0;
    ages_result r = api->default_grass_variety(ctx, &grass);
    if (r < 0) return r;
    grass.layer = 0;
    grass.density = 40.0f;
    r = api->grass_set_varieties(ctx, s->terrain, &grass, 1);
    if (r < 0) return r;

    r = api->default_foliage_type(ctx, &type);
    if (r < 0) return r;
    sim.size = sizeof sim;
    sim.version = AGES_TERRAIN_FOLIAGE_SIM_VERSION;
    r = api->default_foliage_sim(ctx, &sim);
    if (r < 0) return r;
    sim.tile_size = 20.0f;
    sim.unique_tiles = 2;
    out.data = seeds;
    out.count = 2048;
    out.stride = sizeof seeds[0];
    out._pad0 = 0;
    r = api->foliage_simulate(ctx, &type, 1, &sim, &out, &seed_count);
    if (r < 0) return r;
    ages_cli_trace(env, seeds, seed_count * sizeof seeds[0]);

    region.size = sizeof region;
    region.version = AGES_TERRAIN_FOLIAGE_REGION_VERSION;
    region.max_right = region.max_forward = 30.0f;
    in.data = seeds;
    in.count = seed_count;
    in.stride = sizeof seeds[0];
    in._pad0 = 0;
    out.data = placed;
    out.count = 1024;
    out.stride = sizeof placed[0];
    r = api->foliage_place(ctx, s->terrain, &type, 1, &in, &sim, &region, &out, &count);
    if (r < 0) return r;
    ages_cli_trace(env, placed, count * sizeof placed[0]);

    r = api->foliage_set_create(ctx, s->terrain, &type, 1, 10.0f, &s->foliage);
    if (r < 0) return r;
    in.data = placed;
    in.count = count;
    in.stride = sizeof placed[0];
    return api->foliage_add(ctx, s->foliage, &in, 0);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    terrain_state* s = (terrain_state*)state;
    const ages_terrain_api* api = (const ages_terrain_api*)env->system.api;
    ages_terrain_desc d;
    ages_terrain_view_desc v = {0};
    ages_result r = api->default_terrain_desc(env->system.ctx, &d);
    if (r < 0) return r;
    s->lcg = 12345u;
    d.asset_id = ASSET;
    r = api->terrain_create(env->system.ctx, &d, &s->terrain);
    if (r < 0) return r;
    v.size = sizeof v;
    v.version = AGES_TERRAIN_VIEW_DESC_VERSION;
    r = api->view_create(env->system.ctx, s->terrain, &v, &s->view);
    if (r < 0) return r;
    return vegetation(env, s);
}

static ages_result frame(ages_cli_env* env, void* state)
{
    terrain_state* s = (terrain_state*)state;
    const ages_terrain_api* api = (const ages_terrain_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    ages_result r;

    if (env->frame % 5 == 0) {
        ages_terrain_brush b = {0};
        ages_terrain_dirty dirty;
        b.size = sizeof b;
        b.version = AGES_TERRAIN_BRUSH_VERSION;
        b.op = (int32_t)(env->frame / 5 % 9);
        b.layer = env->frame % 2;
        b.center = point(env->space, roll(s, 30.0f), roll(s, 30.0f), 0.0f);
        b.radius = 1.0f + roll(s, 6.0f);
        b.falloff = 0.5f;
        b.strength = b.op == AGES_TERRAIN_BRUSH_RAISE ? roll(s, 2.0f) - 1.0f : 0.5f;
        b.target_height = 1.0f;
        b.seed = env->frame;
        b.noise_scale = 3.0f;
        r = api->edit_apply(ctx, s->terrain, &b, &dirty);
        if (r < 0) return r;
        ages_cli_trace(env, &dirty, sizeof dirty);
    }

    {
        ages_terrain_view_params p = {0};
        ages_terrain_draw_instance instances[4];
        ages_terrain_draw_list list = {0};
        ages_view out;
        float lod[4];
        p.size = sizeof p;
        p.version = AGES_TERRAIN_VIEW_PARAMS_VERSION;
        p.position = point(env->space, roll(s, 30.0f), roll(s, 30.0f), 5.0f + roll(s, 200.0f));
        p.screen_multiple = 1.0f;
        p.lod_distance_scale = 1.0f;
        r = api->lod_range(ctx, s->terrain, &p, 0, 4, lod);
        if (r < 0) return r;
        list.size = sizeof list;
        list.version = AGES_TERRAIN_DRAW_LIST_VERSION;
        out.data = instances;
        out.count = 4;
        out.stride = sizeof instances[0];
        out._pad0 = 0;
        r = api->build_draw_list(ctx, s->terrain, &p, lod, &out, &list);
        if (r < 0) return r;
        ages_cli_trace(env, lod, sizeof lod);
        ages_cli_trace(env, instances, list.total * sizeof instances[0]);
    }

    {
        ages_vec3 at = point(env->space, roll(s, 30.0f), roll(s, 30.0f), 100.0f);
        ages_terrain_sample sample;
        ages_terrain_ray ray = {0};
        ages_terrain_hit hit;
        r = api->sample_range(ctx, s->terrain, &at, 0, 1, &sample);
        if (r < 0) return r;
        ray.origin = at;
        ray.direction = point(env->space, 0.0f, 0.0f, -1.0f);
        ray.max_distance = 500.0f;
        r = api->raycast_range(ctx, s->terrain, &ray, 0, 1, &hit);
        if (r < 0) return r;
        ages_cli_trace(env, &sample, sizeof sample);
        ages_cli_trace(env, &hit, sizeof hit);
    }

    {
        ages_terrain_grass_view g = {0};
        ages_terrain_grass_cell build[4], drop[4];
        ages_transform transforms[200]; /* 2 cells of at most 100 */
        uint32_t counts[2], builds = 0, drops = 0;
        ages_view bv, dv;
        g.size = sizeof g;
        g.version = AGES_TERRAIN_GRASS_VIEW_VERSION;
        g.position = point(env->space, roll(s, 30.0f), roll(s, 30.0f), 2.0f);
        g.density_scale = 1.0f;
        g.cull_distance_scale = 1.0f;
        g.build_budget = 2;
        bv.data = build;
        bv.count = 4;
        bv.stride = sizeof build[0];
        bv._pad0 = 0;
        dv = bv;
        dv.data = drop;
        r = api->grass_update(ctx, s->terrain, s->view, &g, &bv, &builds, &dv, &drops);
        if (r < 0) return r;
        r = api->grass_build_range(ctx, s->terrain, build, 0, builds, 100, transforms, counts);
        if (r < 0) return r;
        ages_cli_trace(env, build, builds * sizeof build[0]);
        ages_cli_trace(env, drop, drops * sizeof drop[0]);
        for (uint32_t i = 0; i < builds; ++i) ages_cli_trace(env, transforms + i * 100, counts[i] * sizeof transforms[0]);
    }

    {
        ages_terrain_view_params p = {0};
        ages_terrain_foliage_info info;
        uint32_t indices[4096], counts[64], removed = 0;
        if (env->frame % 50 == 49) {
            const ages_vec3 c = point(env->space, roll(s, 30.0f), roll(s, 30.0f), 0.0f);
            r = api->foliage_remove_radius(ctx, s->foliage, &c, 2.0f, 1u, &removed);
            if (r < 0) return r;
        }
        r = api->foliage_set_info(ctx, s->foliage, &info);
        if (r < 0) return r;
        ages_cli_trace(env, &info, sizeof info);
        p.size = sizeof p;
        p.version = AGES_TERRAIN_VIEW_PARAMS_VERSION;
        p.position = point(env->space, 15.0f, 15.0f, 5.0f);
        p.screen_multiple = 1.0f;
        p.lod_distance_scale = 1.0f;
        p.max_distance = 5.0f + roll(s, 20.0f);
        if (info.cell_count <= 64 && info.cell_count * info.max_per_cell <= 4096) {
            r = api->foliage_cull_range(ctx, s->foliage, &p, 0, info.cell_count, info.max_per_cell, indices, counts);
            if (r < 0) return r;
            ages_cli_trace(env, counts, info.cell_count * sizeof counts[0]);
        }
    }
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_terrain = {
    "terrain", 0, sizeof(terrain_state), assets, setup, frame, 0,
};
