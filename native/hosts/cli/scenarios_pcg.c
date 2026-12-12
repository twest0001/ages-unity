/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* The procedural generation system, driven as an engine would drive it: a
 * runtime generator over edited terrain, with two grid levels and a dynamic
 * subgraph, follows a moving generation source, and a second generator is
 * reseeded now and then. The trace covers what a host would apply (batches
 * added, changed and removed, and their content), so a swapped run must publish
 * exactly what an unswapped one does. After a swap the sources are set again,
 * as an engine does, and the stale cells regenerate without changing anything. */
#include <string.h>

#include "ages/ages_pcg.h"
#include "ages/ages_pcg_graph.h"
#include "scenarios.h"

/* Node kinds, from the node contract (scenarios use no epic/ header). */
enum {
    KIND_INPUT = 100,
    KIND_OUTPUT = 101,
    KIND_GET_SOURCES = 102,
    KIND_CREATE_POINTS_GRID = 105,
    KIND_SUBGRAPH = 111,
    KIND_SURFACE_SAMPLER = 200,
    KIND_TRANSFORM_POINTS = 400,
    KIND_SELF_PRUNING = 403
};
typedef struct subgraph_settings {
    uint64_t graph_asset_id;
    uint32_t flags; /* 1: dynamic */
    uint32_t pad;
} subgraph_settings;

#define GRAPH_TERRAIN 101u
#define GRAPH_CHILD 102u
#define GRAPH_BLOCK 103u
#define SAMPLES 65
#define SPACING 4.0 /* 256 m square */

typedef struct pcg_state {
    ages_pcg_world world;
    ages_pcg_generator terrain, block;
    uint32_t image;  /* loader generation the sources were last set into */
    uint32_t edits;  /* terrain edits so far */
    int32_t seed;    /* of the second generator */
    uint32_t stops;  /* generation source positions visited */
    uint64_t added;  /* batches published */
    float heights[SAMPLES * SAMPLES];
} pcg_state;

/* ---- a small graph builder ------------------------------------------------- */

#define MAX_NODES 8
#define MAX_PINS 24
#define MAX_EDGES 12

typedef struct graph {
    ages_pcg_node_def nodes[MAX_NODES];
    ages_pcg_pin_def pins[MAX_PINS];
    ages_pcg_edge_def edges[MAX_EDGES];
    uint32_t node_count, pin_count, edge_count;
    uint64_t settings[8];
    uint32_t settings_size;
    uint32_t default_grid_m, input, output;
} graph;

static uint32_t add_node(graph* g, uint32_t kind, uint32_t flags, int32_t seed, uint32_t grid_m)
{
    ages_pcg_node_def* n = &g->nodes[g->node_count];
    n->uid[0] = g->node_count + 1;
    n->kind = kind;
    n->kind_version = 1;
    n->flags = flags;
    n->seed = seed;
    n->grid_m = grid_m;
    n->pin_begin = g->pin_count;
    if (kind == KIND_INPUT) g->input = g->node_count;
    if (kind == KIND_OUTPUT) g->output = g->node_count;
    return g->node_count++;
}

/* Pins of the node added last. */
static uint32_t add_pin(graph* g, const char* label, int32_t direction)
{
    ages_pcg_pin_def* p = &g->pins[g->pin_count];
    p->node = g->node_count - 1;
    p->label = ages_name_id(label);
    p->direction = direction;
    p->data_mask = AGES_PCG_DATA_ANY;
    p->override_field = AGES_PCG_NONE;
    ++g->nodes[p->node].pin_count;
    return g->pin_count++;
}

static void add_edge(graph* g, uint32_t from_pin, uint32_t to_pin)
{
    g->edges[g->edge_count].from_pin = from_pin;
    g->edges[g->edge_count].to_pin = to_pin;
    ++g->edge_count;
}

static uint64_t append(uint8_t* blob, uint64_t at, const void* data, uint64_t size)
{
    at = (at + 7u) & ~7ull;
    if (size) memcpy(blob + at, data, (size_t)size);
    return at + size;
}

static ages_result register_graph(const ages_pcg_api* api, ages_plugin_ctx* ctx, uint64_t id, const graph* g)
{
    uint64_t storage[512];
    uint8_t* blob = (uint8_t*)storage;
    memset(storage, 0, sizeof storage);
    uint64_t at = sizeof(ages_pcg_graph_header);
    at = append(blob, at, g->nodes, g->node_count * sizeof g->nodes[0]);
    at = append(blob, at, g->pins, g->pin_count * sizeof g->pins[0]);
    at = append(blob, at, g->edges, g->edge_count * sizeof g->edges[0]);
    at = append(blob, at, g->settings, g->settings_size);
    at = append(blob, at, "", 1); /* strings: only the empty one */

    ages_pcg_graph_header h;
    memset(&h, 0, sizeof h);
    h.magic = AGES_PCG_GRAPH_MAGIC;
    h.version = AGES_PCG_GRAPH_VERSION;
    h.header_size = sizeof h;
    h.total_size = at;
    h.node_count = g->node_count;
    h.pin_count = g->pin_count;
    h.edge_count = g->edge_count;
    h.input_node = g->input;
    h.output_node = g->output;
    h.default_grid_m = g->default_grid_m;
    h.settings_size = g->settings_size;
    h.strings_size = 1;
    memcpy(blob, &h, sizeof h);

    ages_cview view = {blob, at, 1, 0};
    ages_pcg_asset_info info;
    memset(&info, 0, sizeof info);
    info.size = sizeof info;
    const ages_result r = api->asset_register(ctx, id, view, &info);
    if (r < 0) return r;
    return info.error_count ? AGES_ERR_UNSUPPORTED : AGES_OK; /* a node kind is missing */
}

/* terrain: get sources (64 m) -> sample the surface (32 m) -> transform -> prune
 * -> dynamic subgraph (which transforms again). */
static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    const ages_pcg_api* api = (const ages_pcg_api*)target->api;
    graph g;
    (void)env;
    (void)state;

    memset(&g, 0, sizeof g);
    add_node(&g, KIND_INPUT, 0, 0, 0);
    const uint32_t in = add_pin(&g, "In", AGES_PCG_PIN_OUT);
    add_node(&g, KIND_TRANSFORM_POINTS, AGES_PCG_NODEF_DEBUG, 5, 0);
    const uint32_t move_in = add_pin(&g, "In", AGES_PCG_PIN_IN);
    const uint32_t move_out = add_pin(&g, "Out", AGES_PCG_PIN_OUT);
    add_node(&g, KIND_OUTPUT, 0, 0, 0);
    const uint32_t out = add_pin(&g, "In", AGES_PCG_PIN_IN);
    add_edge(&g, in, move_in);
    add_edge(&g, move_out, out);
    ages_result r = register_graph(api, target->ctx, GRAPH_CHILD, &g);
    if (r < 0) return r;

    memset(&g, 0, sizeof g);
    g.default_grid_m = 64;
    add_node(&g, KIND_INPUT, 0, 0, 0);
    add_pin(&g, "In", AGES_PCG_PIN_OUT);
    add_node(&g, KIND_GET_SOURCES, 0, 0, 0);
    const uint32_t found = add_pin(&g, "Out", AGES_PCG_PIN_OUT);
    add_node(&g, KIND_SURFACE_SAMPLER, 0, 11, 32);
    const uint32_t surface = add_pin(&g, "Surface", AGES_PCG_PIN_IN);
    const uint32_t sampled = add_pin(&g, "Out", AGES_PCG_PIN_OUT);
    add_node(&g, KIND_TRANSFORM_POINTS, 0, 23, 0);
    const uint32_t jitter_in = add_pin(&g, "In", AGES_PCG_PIN_IN);
    const uint32_t jitter_out = add_pin(&g, "Out", AGES_PCG_PIN_OUT);
    add_node(&g, KIND_SELF_PRUNING, AGES_PCG_NODEF_DEBUG, 31, 0);
    const uint32_t prune_in = add_pin(&g, "In", AGES_PCG_PIN_IN);
    const uint32_t prune_out = add_pin(&g, "Out", AGES_PCG_PIN_OUT);
    {
        const subgraph_settings s = {GRAPH_CHILD, 1u, 0u};
        const uint32_t n = add_node(&g, KIND_SUBGRAPH, 0, 0, 0);
        memcpy(g.settings, &s, sizeof s);
        g.settings_size = sizeof s;
        g.nodes[n].settings_size = sizeof s;
    }
    const uint32_t sub_in = add_pin(&g, "In", AGES_PCG_PIN_IN);
    add_pin(&g, "Out", AGES_PCG_PIN_OUT);
    add_node(&g, KIND_OUTPUT, 0, 0, 0);
    add_pin(&g, "In", AGES_PCG_PIN_IN);
    add_edge(&g, found, surface);
    add_edge(&g, sampled, jitter_in);
    add_edge(&g, jitter_out, prune_in);
    add_edge(&g, prune_out, sub_in);
    r = register_graph(api, target->ctx, GRAPH_TERRAIN, &g);
    if (r < 0) return r;

    /* A block of points over the generator's own box. */
    memset(&g, 0, sizeof g);
    add_node(&g, KIND_INPUT, 0, 0, 0);
    add_pin(&g, "In", AGES_PCG_PIN_OUT);
    add_node(&g, KIND_CREATE_POINTS_GRID, AGES_PCG_NODEF_DEBUG, 3, 0);
    add_pin(&g, "Out", AGES_PCG_PIN_OUT);
    add_node(&g, KIND_OUTPUT, 0, 0, 0);
    add_pin(&g, "In", AGES_PCG_PIN_IN);
    return register_graph(api, target->ctx, GRAPH_BLOCK, &g);
}

/* ---- the world ---------------------------------------------------------------- */

static float height_at(uint32_t i, uint32_t j) { return (float)((i * 7u + j * 13u) % 11u) * 0.25f; }

static ages_result set_terrain(const ages_pcg_api* api, ages_plugin_ctx* ctx, const pcg_state* s)
{
    ages_pcg_heightfield_desc h;
    ages_pcg_source_desc d;
    memset(&h, 0, sizeof h);
    h.size = sizeof h;
    h.version = AGES_PCG_HEIGHTFIELD_DESC_VERSION;
    h.samples_x = h.samples_y = SAMPLES;
    h.spacing_x = h.spacing_y = SPACING;
    h.height_scale = 1.0;
    h.heights.data = s->heights;
    h.heights.count = SAMPLES * SAMPLES;
    h.heights.stride = sizeof(float);
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_PCG_SOURCE_DESC_VERSION;
    d.source_id = 1;
    d.revision = s->edits + 1u;
    d.kind = AGES_PCG_SOURCE_HEIGHTFIELD;
    d.transform.rot.w = 1.0;
    d.transform.scale.x = d.transform.scale.y = d.transform.scale.z = 1.0;
    d.kind_desc = &h;
    return api->source_set(ctx, s->world, &d);
}

/* Right is -y: the area is x 0..256 (forward), y -256..0. */
static ages_pcg_generator_desc generator_desc(uint64_t asset, double x, double y, double half, uint32_t flags,
                                              int32_t seed)
{
    ages_pcg_generator_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_PCG_GENERATOR_DESC_VERSION;
    d.graph_asset_id = asset;
    d.user = asset;
    d.transform.rot.w = 1.0;
    d.transform.scale.x = d.transform.scale.y = d.transform.scale.z = 1.0;
    d.transform.pos.x = x;
    d.transform.pos.y = y;
    d.half_extents.x = d.half_extents.y = half;
    d.half_extents.z = 64.0;
    d.flags = flags;
    d.seed = seed;
    return d;
}

static ages_result move_source(const ages_pcg_api* api, ages_plugin_ctx* ctx, const pcg_state* s)
{
    /* The third stop is far outside: everything is cleaned there. */
    static const double path[6][2] = {{32, -32}, {96, -48}, {600, -600}, {176, -96}, {224, -224}, {64, -192}};
    ages_pcg_gen_source eye;
    memset(&eye, 0, sizeof eye);
    eye.id = 1;
    eye.position.x = path[s->stops % 6u][0];
    eye.position.y = path[s->stops % 6u][1];
    return api->gen_sources_set(ctx, s->world, &eye, 1);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    pcg_state* s = (pcg_state*)state;
    const ages_pcg_api* api = (const ages_pcg_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    ages_pcg_world_desc w;
    memset(&w, 0, sizeof w);
    w.size = sizeof w;
    w.version = AGES_PCG_WORLD_DESC_VERSION;
    ages_result r = api->world_create(ctx, &w, &s->world);
    if (r < 0) return r;
    for (uint32_t j = 0; j < SAMPLES; ++j)
        for (uint32_t i = 0; i < SAMPLES; ++i) s->heights[j * SAMPLES + i] = height_at(i, j);
    s->image = env->system.generation;
    r = set_terrain(api, ctx, s);
    if (r < 0) return r;
    r = move_source(api, ctx, s);
    if (r < 0) return r;
    ages_pcg_generator_desc d =
        generator_desc(GRAPH_TERRAIN, 128, -128, 128, AGES_PCG_GEN_PARTITIONED | AGES_PCG_GEN_RUNTIME, 1234);
    r = api->generator_create(ctx, s->world, &d, &s->terrain);
    if (r < 0) return r;
    s->seed = 1;
    d = generator_desc(GRAPH_BLOCK, 300, -300, 8, 0, s->seed);
    r = api->generator_create(ctx, s->world, &d, &s->block);
    if (r < 0) return r;
    return api->generator_request(ctx, s->block, AGES_PCG_REQUEST_GENERATE, 0);
}

/* What a host would apply. Cell and idle events are left out: stale cells
 * regenerate after a swap and report them again without changing a batch. */
static ages_result follow_events(ages_cli_env* env, pcg_state* s)
{
    const ages_pcg_api* api = (const ages_pcg_api*)env->system.api;
    ages_pcg_event events[32];
    uint32_t n = 0;
    do {
        ages_result r = api->events_drain(env->system.ctx, s->world, events, 32, &n);
        if (r < 0) return r;
        for (uint32_t i = 0; i < n; ++i) {
            const ages_pcg_event* e = &events[i];
            if (e->kind == AGES_PCG_EVENT_NODE_ERROR) return AGES_ERR_INTERNAL;
            if (e->kind != AGES_PCG_EVENT_BATCH_ADDED && e->kind != AGES_PCG_EVENT_BATCH_CHANGED &&
                e->kind != AGES_PCG_EVENT_BATCH_REMOVED)
                continue;
            ages_cli_trace(env, &e->kind, sizeof e->kind);
            ages_cli_trace(env, &e->cell, sizeof e->cell);
            ages_cli_trace(env, &e->batch_id, sizeof e->batch_id);
            if (e->kind == AGES_PCG_EVENT_BATCH_REMOVED) continue;
            ages_pcg_batch_info info;
            memset(&info, 0, sizeof info);
            info.size = sizeof info;
            r = api->batch_info(env->system.ctx, s->world, e->batch_id, &info);
            if (r < 0) return r;
            ages_cli_trace(env, &info.content_hash, sizeof info.content_hash);
            ages_cli_trace(env, &info.instance_count, sizeof info.instance_count);
            if (e->kind == AGES_PCG_EVENT_BATCH_ADDED) ++s->added;
        }
    } while (n);
    return AGES_OK;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    pcg_state* s = (pcg_state*)state;
    const ages_pcg_api* api = (const ages_pcg_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    ages_result r = AGES_OK;
    if (s->image != env->system.generation) { /* swapped: the sources are host data */
        s->image = env->system.generation;
        r = set_terrain(api, ctx, s);
        if (r < 0) return r;
    }
    if (env->frame % 97u == 50u) { /* raise a patch of terrain */
        const uint32_t at_x = (s->edits * 17u) % (SAMPLES - 6u), at_y = (s->edits * 29u) % (SAMPLES - 6u);
        for (uint32_t j = at_y; j < at_y + 6u; ++j)
            for (uint32_t i = at_x; i < at_x + 6u; ++i) s->heights[j * SAMPLES + i] += 0.5f;
        ++s->edits;
        r = set_terrain(api, ctx, s);
        if (r < 0) return r;
    }
    if (env->frame % 31u == 30u) {
        ++s->stops;
        r = move_source(api, ctx, s);
        if (r < 0) return r;
    }
    if (env->frame % 211u == 100u) {
        const ages_pcg_generator_desc d = generator_desc(GRAPH_BLOCK, 300, -300, 8, 0, ++s->seed);
        r = api->generator_update(ctx, s->block, &d);
        if (r < 0) return r;
        r = api->generator_request(ctx, s->block, AGES_PCG_REQUEST_REFRESH, 0);
        if (r < 0) return r;
    }
    int32_t status = 0;
    r = api->exec_run_blocking(ctx, s->world, 0, &status);
    if (r < 0) return r;
    if (status != AGES_PCG_STATUS_IDLE) return AGES_ERR_INTERNAL;
    r = follow_events(env, s);
    if (r < 0) return r;
    if (env->frame == 40u && !s->added) return AGES_ERR_INTERNAL; /* nothing was generated */
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_pcg = {
    "pcg", 0, sizeof(pcg_state), assets, setup, frame, 0,
};
