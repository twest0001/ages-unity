/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* World streaming: a simulated engine on a map of 64 x 64 cells.
 *
 * Layout: a square grid with two levels (64 x 64 cells of 128, 32 x 32 of 256),
 * two always-loaded cells, a proxy grid (cells of 512, twice the loading range)
 * with one proxy per level-0 cell, and two layers. A proxy cell has the layer
 * set of the cells it stands in for.
 *
 * Two sources: one walks a loop and activates what it sees; the other only
 * loads, looks through a sector and teleports now and then. The engine finishes
 * every op 1..5 frames later, fails 2% of loads and activations, and toggles the
 * layers. Every frame it checks the library's promises and stops on the first
 * one broken. All of the engine's state lives here, so it survives hot-swaps. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ages/ages_stream.h"
#include "scenarios.h"

#define N0 64                 /* level-0 cells per side */
#define N1 32                 /* level-1 cells per side */
#define NP 16                 /* proxy cells per side */
#define SETS 3                /* layer sets: none, event, night */
#define CELL 128.0f
#define PROXY_CELL 512.0f
#define RANGE 384.0f
#define PROXY_RANGE 768.0f
#define UNLOAD_SCALE 1.1f
#define WARMUP 5
#define MAX_CELLS (N0 * N0 + N1 * N1 + NP * NP * SETS + 2)
#define MAX_PROXIES (N0 * N0)
#define MAX_COMMANDS (MAX_CELLS + MAX_PROXIES)
#define LAYOUT_ID 1ull
#define CHECK_FRAME 2999      /* by then every kind of op must have happened */

typedef struct stream_state {
    ages_stream_world world;
    uint32_t generation;
    uint8_t* layout;
    uint64_t layout_size, layout_cap;

    /* the map, as the engine knows it */
    uint32_t cell_count, proxy_count;
    float box[MAX_CELLS][4]; /* x0, y0, x1, y1 */
    uint8_t grid[MAX_CELLS], level0[MAX_CELLS], always[MAX_CELLS], set[MAX_CELLS];
    uint32_t proxy_cell[MAX_PROXIES], proxy_source[MAX_PROXIES];
    uint32_t proxy_of[MAX_CELLS]; /* of a level-0 cell */

    /* the engine */
    uint8_t state[MAX_CELLS]; /* 0 unloaded, 1 loaded, 2 activated */
    uint8_t op[MAX_CELLS];    /* in flight */
    uint32_t due[MAX_CELLS];
    uint32_t active_since[MAX_CELLS];
    uint32_t failed_at[MAX_CELLS]; /* frame + 1; 0 = never */
    uint8_t proxy_state[MAX_PROXIES]; /* 0 hidden, 1 warm, 2 shown */
    int32_t layer[2];
    uint32_t lcg;
    uint32_t settle_until; /* no coverage check before this frame */
    uint32_t frames_checked;

    uint64_t ops[8];
    uint64_t failures, covered, held_by_proxy, deferred;

    ages_stream_command commands[MAX_COMMANDS];
    ages_stream_cell_report reports[MAX_CELLS];
    ages_stream_cell_runtime runtime[MAX_CELLS];
} stream_state;

#define VIOLATION(...)                                         \
    do {                                                       \
        fprintf(stderr, "stream frame %u: ", env->frame);      \
        fprintf(stderr, __VA_ARGS__);                          \
        fputc('\n', stderr);                                   \
        return AGES_ERR_INTERNAL;                              \
    } while (0)

#define TRY(call)                                                              \
    do {                                                                       \
        const ages_result r_ = (call);                                         \
        if (r_ < 0) {                                                          \
            fprintf(stderr, "stream: %s failed (%d)\n", #call, (int)r_);       \
            return r_;                                                         \
        }                                                                      \
    } while (0)

static uint32_t random_below(stream_state* s, uint32_t n)
{
    s->lcg = s->lcg * 1664525u + 1013904223u;
    return (s->lcg >> 8) % n;
}

/* ---- the layout ------------------------------------------------------------- */

typedef struct builder {
    ages_stream_cell_desc cells[MAX_CELLS];
    uint32_t indices[MAX_CELLS];
    ages_stream_proxy_desc proxies[MAX_PROXIES];
    uint32_t host_of[NP][NP][SETS]; /* proxy cell index + 1 */
    uint32_t index_count;
} builder;

static uint32_t add_cell(stream_state* s, builder* b, uint32_t grid, int32_t level, int32_t x, int32_t y, float size,
                         uint32_t set, uint32_t flags)
{
    const uint32_t i = s->cell_count++;
    ages_stream_cell_desc* c = &b->cells[i];
    s->box[i][0] = (float)x * size;
    s->box[i][1] = (float)y * size;
    s->box[i][2] = (float)(x + 1) * size;
    s->box[i][3] = (float)(y + 1) * size;
    s->grid[i] = (uint8_t)grid;
    s->set[i] = (uint8_t)set;
    s->always[i] = (flags & AGES_STREAM_CELL_ALWAYS_LOADED) != 0;
    s->level0[i] = level == 0 && grid == 0;

    /* Stable across re-cooks: grid, level, coordinates and layer set. */
    c->key = ((uint64_t)grid << 60) | ((uint64_t)(s->always[i] ? 15 : level) << 52) | ((uint64_t)set << 40) |
             ((uint64_t)(uint32_t)x << 20) | (uint64_t)(uint32_t)y;
    c->payload = i + 1u;
    c->bounds.min.x = s->box[i][0];
    c->bounds.min.y = s->box[i][1];
    c->bounds.max.x = s->box[i][2];
    c->bounds.max.y = s->box[i][3];
    c->bounds.max.z = 64.0f;
    c->content = c->bounds;
    c->grid = grid;
    c->level = level;
    c->coord[0] = x;
    c->coord[1] = y;
    c->layer_first = b->index_count;
    if (set) {
        b->indices[b->index_count++] = set - 1u;
        c->layer_count = 1;
    }
    c->flags = flags;
    return i;
}

static ages_result AGES_CALL collect(void* user, const void* data, uint64_t size)
{
    stream_state* s = (stream_state*)user;
    if (s->layout_size + size > s->layout_cap) {
        const uint64_t cap = (s->layout_size + size) * 2;
        uint8_t* bigger = (uint8_t*)realloc(s->layout, (size_t)cap);
        if (!bigger) return AGES_ERR_OUT_OF_MEMORY;
        s->layout = bigger;
        s->layout_cap = cap;
    }
    memcpy(s->layout + s->layout_size, data, (size_t)size);
    s->layout_size += size;
    return AGES_OK;
}

static ages_cview view(const void* data, uint64_t count, uint64_t stride)
{
    ages_cview v;
    memset(&v, 0, sizeof v);
    v.data = data;
    v.count = count;
    v.stride = stride;
    return v;
}

static ages_result cook(stream_state* s, const ages_stream_api* api, ages_plugin_ctx* ctx)
{
    builder* b = (builder*)calloc(1, sizeof *b);
    if (!b) return AGES_ERR_OUT_OF_MEMORY;

    ages_stream_grid_desc grids[2];
    memset(grids, 0, sizeof grids);
    grids[0].name_id = ages_name_id("main");
    grids[0].kind = AGES_STREAM_GRID_SQUARE;
    grids[0].cell_size = CELL;
    grids[0].loading_range = RANGE;
    grids[0].proxy_source_grid = AGES_STREAM_NONE;
    grids[1] = grids[0];
    grids[1].name_id = ages_name_id("proxy");
    grids[1].cell_size = PROXY_CELL;
    grids[1].loading_range = PROXY_RANGE;
    grids[1].flags = AGES_STREAM_GRID_PROXY;
    grids[1].proxy_source_grid = 0;

    ages_stream_layer_desc layers[2];
    memset(layers, 0, sizeof layers);
    layers[0].name_id = ages_name_id("event");
    layers[0].parent = AGES_STREAM_NONE;
    layers[0].initial_state = AGES_STREAM_UNLOADED;
    layers[1].name_id = ages_name_id("night");
    layers[1].parent = AGES_STREAM_NONE;
    layers[1].initial_state = AGES_STREAM_ACTIVATED;

    const uint32_t flat = AGES_STREAM_CELL_SPATIAL | AGES_STREAM_CELL_2D;
    add_cell(s, b, 0, INT32_MAX, 0, 0, CELL, 0, AGES_STREAM_CELL_ALWAYS_LOADED);
    add_cell(s, b, 0, INT32_MAX, 1, 0, CELL, 0, AGES_STREAM_CELL_ALWAYS_LOADED);
    for (int32_t y = 0; y < N1; ++y)
        for (int32_t x = 0; x < N1; ++x) add_cell(s, b, 0, 1, x, y, CELL * 2, 0, flat);
    for (int32_t y = 0; y < N0; ++y) {
        for (int32_t x = 0; x < N0; ++x) {
            const uint32_t i = (uint32_t)(y * N0 + x);
            const uint32_t set = i % 9 == 4 ? 1u : i % 13 == 6 ? 2u : 0u;
            const uint32_t cell = add_cell(s, b, 0, 0, x, y, CELL, set, flat);
            const int32_t px = x / (N0 / NP), py = y / (N0 / NP);
            if (!b->host_of[py][px][set])
                /* Level 2: proxy cells stream ahead of what they replace. */
                b->host_of[py][px][set] =
                    add_cell(s, b, 1, 2, px, py, PROXY_CELL, set, flat | AGES_STREAM_CELL_PROXY) + 1u;
            const uint32_t p = s->proxy_count++;
            s->proxy_cell[p] = b->host_of[py][px][set] - 1u;
            s->proxy_source[p] = cell;
            s->proxy_of[cell] = p;
            b->proxies[p].payload = 1000000u + p;
            b->proxies[p].proxy_cell = s->proxy_cell[p];
            b->proxies[p].source_cell = cell;
        }
    }

    ages_stream_layout_desc desc;
    memset(&desc, 0, sizeof desc);
    desc.size = sizeof desc;
    desc.version = 1;
    desc.grids = view(grids, 2, sizeof grids[0]);
    desc.layers = view(layers, 2, sizeof layers[0]);
    desc.layer_indices = view(b->indices, b->index_count, sizeof b->indices[0]);
    desc.cells = view(b->cells, s->cell_count, sizeof b->cells[0]);
    desc.proxies = view(b->proxies, s->proxy_count, sizeof b->proxies[0]);
    const ages_writer writer = {s, collect};
    const ages_result r = api->layout_cook(ctx, &desc, &writer);
    free(b);
    return r;
}

/* ---- sources ---------------------------------------------------------------- */

typedef struct pose {
    float x, y, yaw;
} pose;

/* A point `travelled` units along a closed path. */
static pose walk(const float (*points)[2], int count, double travelled)
{
    double total = 0.0;
    for (int i = 0; i < count; ++i) {
        const float dx = points[(i + 1) % count][0] - points[i][0], dy = points[(i + 1) % count][1] - points[i][1];
        total += sqrtf(dx * dx + dy * dy);
    }
    double left = fmod(travelled, total);
    pose p = {points[0][0], points[0][1], 0.0f};
    for (int i = 0; i < count; ++i) {
        const float dx = points[(i + 1) % count][0] - points[i][0], dy = points[(i + 1) % count][1] - points[i][1];
        const float length = sqrtf(dx * dx + dy * dy);
        if (left <= length) {
            const float t = (float)(left / length);
            p.x = points[i][0] + dx * t;
            p.y = points[i][1] + dy * t;
            p.yaw = atan2f(dy, dx);
            break;
        }
        left -= length;
    }
    return p;
}

static const float path_a[4][2] = {{900, 900}, {7200, 1400}, {6600, 7100}, {1300, 6100}};
static const float path_b[5][2] = {{4000, 700}, {7400, 4200}, {4200, 4300}, {2200, 7400}, {700, 3300}};
#define TELEPORT_EVERY 1500u

static void make_sources(uint32_t frame, ages_stream_source sources[2], ages_stream_shape shapes[2])
{
    memset(sources, 0, 2 * sizeof sources[0]);
    memset(shapes, 0, 2 * sizeof shapes[0]);
    const pose a = walk(path_a, 4, frame * 4.0);
    const pose b = walk(path_b, 5, frame * 3.0 + (double)(frame / TELEPORT_EVERY) * 5300.0);
    const pose poses[2] = {a, b};
    for (int i = 0; i < 2; ++i) {
        sources[i].id = 100u + (uint64_t)i;
        sources[i].position.x = poses[i].x;
        sources[i].position.y = poses[i].y;
        sources[i].rotation.z = sinf(poses[i].yaw * 0.5f); /* forward is +x, up +z */
        sources[i].rotation.w = cosf(poses[i].yaw * 0.5f);
    }
    sources[0].target_state = AGES_STREAM_ACTIVATED;
    sources[0].priority = 64;
    sources[0].flags = AGES_STREAM_SRC_BLOCK_ON_SLOW | AGES_STREAM_SRC_VELOCITY_SORT;
    sources[1].target_state = AGES_STREAM_LOADED;
    sources[1].priority = 128;
    sources[1].shape_count = 2;
    if (frame && frame % TELEPORT_EVERY == 0) sources[1].flags |= AGES_STREAM_SRC_TELEPORTED;
    /* A long look ahead and a small bubble around. */
    for (int i = 0; i < 2; ++i) {
        shapes[i].local_rotation.w = 1.0f;
        shapes[i].flags = AGES_STREAM_SHAPE_GRID_RANGE;
    }
    shapes[0].flags |= AGES_STREAM_SHAPE_SECTOR;
    shapes[0].range_scale = 1.5f;
    shapes[0].sector_angle = 1.5f;
    shapes[1].range_scale = 0.5f;
}

static float distance_to(const stream_state* s, uint32_t cell, float x, float y)
{
    const float* b = s->box[cell];
    const float dx = x < b[0] ? b[0] - x : x > b[2] ? x - b[2] : 0.0f;
    const float dy = y < b[1] ? b[1] - y : y > b[3] ? y - b[3] : 0.0f;
    return sqrtf(dx * dx + dy * dy);
}

static int32_t allowed(const stream_state* s, uint32_t cell)
{
    return s->set[cell] ? s->layer[s->set[cell] - 1] : AGES_STREAM_ACTIVATED;
}

static int is_hide(uint32_t op) { return op == AGES_STREAM_OP_DEACTIVATE || op == AGES_STREAM_OP_UNLOAD; }

/* ---- the scenario ----------------------------------------------------------- */

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    (void)env;
    stream_state* s = (stream_state*)state;
    const ages_stream_api* api = (const ages_stream_api*)target->api;
    if (!s->layout) TRY(cook(s, api, target->ctx));
    return api->layout_register(target->ctx, LAYOUT_ID, s->layout, s->layout_size);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    stream_state* s = (stream_state*)state;
    const ages_stream_api* api = (const ages_stream_api*)env->system.api;
    ages_stream_config config;
    TRY(api->config_default(env->system.ctx, &config));
    config.unload_range_scale = UNLOAD_SCALE;
    config.min_resident_frames = 10;
    config.proxy_warmup_frames = WARMUP;
    config.max_activates_per_frame = 2;
    config.max_deactivates_per_frame = 4;
    config.max_unloads_per_frame = 8;
    ages_stream_world_desc desc;
    memset(&desc, 0, sizeof desc);
    desc.size = sizeof desc;
    desc.version = 1;
    desc.layout_asset_id = LAYOUT_ID;
    desc.config = &config;
    TRY(api->world_create(env->system.ctx, &desc, &s->world));
    s->generation = env->system.generation;
    s->layer[0] = AGES_STREAM_UNLOADED;
    s->layer[1] = AGES_STREAM_ACTIVATED;
    s->lcg = 7u;
    s->settle_until = 300;
    return AGES_OK;
}

/* The engine's side of the start of a frame: ops finish, layers change. */
static ages_result engine_step(ages_cli_env* env, stream_state* s, const ages_stream_api* api)
{
    uint32_t count = 0;
    if (env->system.generation != s->generation) {
        /* The binding rule after a swap: report everything that is not unloaded. */
        s->generation = env->system.generation;
        for (uint32_t c = 0; c < s->cell_count; ++c)
            if (s->state[c]) {
                s->reports[count].cell = c;
                s->reports[count++].state = s->state[c];
            }
        TRY(api->cells_report(env->system.ctx, s->world, view(s->reports, count, sizeof s->reports[0])));
        count = 0;
    }
    for (uint32_t c = 0; c < s->cell_count; ++c) {
        if (!s->op[c] || s->due[c] > env->frame) continue;
        const uint32_t op = s->op[c];
        int32_t result = op == AGES_STREAM_OP_ACTIVATE ? AGES_STREAM_ACTIVATED
                         : op == AGES_STREAM_OP_UNLOAD ? AGES_STREAM_UNLOADED
                                                       : AGES_STREAM_LOADED;
        if (!is_hide(op) && random_below(s, 50) == 0) {
            result = AGES_STREAM_FAILED;
            s->failed_at[c] = env->frame + 1;
            ++s->failures;
        }
        s->op[c] = 0;
        s->state[c] = (uint8_t)(result == AGES_STREAM_FAILED ? 0 : result);
        if (result == AGES_STREAM_ACTIVATED) s->active_since[c] = env->frame;
        /* Proxies go with the cell that holds them. */
        if (s->grid[c] == 1 && s->state[c] != AGES_STREAM_ACTIVATED)
            for (uint32_t p = 0; p < s->proxy_count; ++p)
                if (s->proxy_cell[p] == c) s->proxy_state[p] = 0;
        s->reports[count].cell = c;
        s->reports[count++].state = result;
    }
    TRY(api->cells_report(env->system.ctx, s->world, view(s->reports, count, sizeof s->reports[0])));

    ages_stream_layer_state toggle;
    if (env->frame && env->frame % 1301 == 0) {
        s->layer[0] = s->layer[0] == AGES_STREAM_ACTIVATED ? AGES_STREAM_UNLOADED : AGES_STREAM_ACTIVATED;
        toggle.layer = 0;
        toggle.state = s->layer[0];
        TRY(api->layers_set_state(env->system.ctx, s->world, view(&toggle, 1, sizeof toggle)));
        s->settle_until = env->frame + 200;
    }
    if (env->frame && env->frame % 1999 == 0) {
        s->layer[1] = s->layer[1] == AGES_STREAM_ACTIVATED ? AGES_STREAM_LOADED : AGES_STREAM_ACTIVATED;
        toggle.layer = 1;
        toggle.state = s->layer[1];
        TRY(api->layers_set_state(env->system.ctx, s->world, view(&toggle, 1, sizeof toggle)));
        s->settle_until = env->frame + 200;
    }
    return AGES_OK;
}

static ages_result execute(ages_cli_env* env, stream_state* s, const ages_stream_frame_result* result)
{
    uint32_t activates = 0, deactivates = 0, unloads = 0;
    for (uint64_t i = 0; i < result->command_count; ++i) {
        const ages_stream_command* cmd = &s->commands[i];
        const uint32_t n = cmd->index;
        if (cmd->op == AGES_STREAM_OP_NONE || cmd->op > AGES_STREAM_OP_PROXY_HIDE) VIOLATION("unknown op %u", cmd->op);
        ++s->ops[cmd->op];

        if (cmd->op >= AGES_STREAM_OP_PROXY_WARMUP) {
            if (n >= s->proxy_count) VIOLATION("proxy %u out of range", n);
            const uint32_t holder = s->proxy_cell[n];
            if (s->state[holder] != AGES_STREAM_ACTIVATED) VIOLATION("proxy op %u while its cell %u is not active", cmd->op, holder);
            if (cmd->op != AGES_STREAM_OP_PROXY_HIDE && is_hide(s->op[holder]))
                VIOLATION("proxy %u shown in cell %u which is leaving", n, holder);
            s->proxy_state[n] = (uint8_t)(cmd->op == AGES_STREAM_OP_PROXY_SHOW     ? 2
                                          : cmd->op == AGES_STREAM_OP_PROXY_WARMUP ? 1
                                                                                   : 0);
            continue;
        }

        if (n >= s->cell_count) VIOLATION("cell %u out of range", n);
        if (cmd->payload != n + 1u) VIOLATION("cell %u has the wrong payload", n);
        if (s->op[n]) VIOLATION("cell %u: op %u while op %u is in flight", n, cmd->op, s->op[n]);
        const uint32_t have = s->state[n];
        const int fits = cmd->op == AGES_STREAM_OP_LOAD         ? have == 0
                         : cmd->op == AGES_STREAM_OP_ACTIVATE   ? have == 1
                         : cmd->op == AGES_STREAM_OP_DEACTIVATE ? have == 2
                                                                : have != 0;
        if (!fits) VIOLATION("cell %u: op %u in state %u", n, cmd->op, have);
        if (!s->always[n]) {
            activates += cmd->op == AGES_STREAM_OP_ACTIVATE;
            deactivates += cmd->op == AGES_STREAM_OP_DEACTIVATE;
            unloads += cmd->op == AGES_STREAM_OP_UNLOAD;
        }
        s->op[n] = (uint8_t)cmd->op;
        s->due[n] = env->frame + 1 + random_below(s, 5);
    }
    if (activates > 2 || deactivates > 4 || unloads > 8)
        VIOLATION("caps: %u activations, %u deactivations, %u unloads", activates, deactivates, unloads);
    return AGES_OK;
}

static ages_result verify(ages_cli_env* env, stream_state* s, const ages_stream_api* api,
                          const ages_stream_source sources[2], const ages_stream_frame_result* result)
{
    ages_view out;
    memset(&out, 0, sizeof out);
    out.data = s->runtime;
    out.count = s->cell_count;
    out.stride = sizeof s->runtime[0];
    TRY(api->cells_read(env->system.ctx, s->world, 0, out));

    uint32_t loading = 0, loaded = 0;
    for (uint32_t c = 0; c < s->cell_count; ++c) {
        const ages_stream_cell_runtime* r = &s->runtime[c];
        loading += s->op[c] == AGES_STREAM_OP_LOAD && !s->always[c];
        loaded += s->state[c] != 0;
        if (r->current != s->state[c] || r->pending_op != s->op[c])
            VIOLATION("cell %u: library has %d/%u, engine %u/%u", c, r->current, r->pending_op, s->state[c], s->op[c]);
        if (r->wanted == 0) continue;
        if (r->wanted > allowed(s, c)) VIOLATION("cell %u wanted %d above its layers", c, r->wanted);
        if (s->always[c]) continue;
        /* Wanted cells lie within range, or within the hysteresis margin. The
         * second source looks 1.5 ranges ahead. The slack covers movement too
         * small to trigger a new query. */
        const float range = s->grid[c] == 1 ? PROXY_RANGE : RANGE;
        const int near = distance_to(s, c, sources[0].position.x, sources[0].position.y) <= range * UNLOAD_SCALE + 5 ||
                         distance_to(s, c, sources[1].position.x, sources[1].position.y) <=
                             range * 1.5f * UNLOAD_SCALE + 5;
        if (!near) VIOLATION("cell %u wanted but out of every range", c);
    }
    if (loading > 4) VIOLATION("%u loads in flight", loading);
    if (loading != result->loads_in_flight || loaded != result->cells_loaded)
        VIOLATION("counts: loading %u/%u, loaded %u/%u", result->loads_in_flight, loading, result->cells_loaded,
                  loaded);

    /* No pop: a cell is only told to hide once its stand-in is up. */
    for (uint64_t i = 0; i < result->command_count; ++i) {
        const ages_stream_command* cmd = &s->commands[i];
        const uint32_t c = cmd->index;
        if (cmd->op >= AGES_STREAM_OP_PROXY_WARMUP || !is_hide(cmd->op) || !s->level0[c]) continue;
        if (s->state[c] != AGES_STREAM_ACTIVATED || allowed(s, c) != AGES_STREAM_ACTIVATED) continue;
        const uint32_t p = s->proxy_of[c], holder = s->proxy_cell[p];
        if (s->state[holder] != AGES_STREAM_ACTIVATED || is_hide(s->op[holder]) ||
            env->frame - s->active_since[holder] < WARMUP + 2)
            continue;
        if (s->proxy_state[p] != 2) VIOLATION("cell %u hides before proxy %u is shown", c, p);
        ++s->held_by_proxy;
    }

    /* No holes: around the activating source, the real cell or its proxy shows. */
    if (env->frame < s->settle_until) return AGES_OK;
    for (uint32_t p = 0; p < s->proxy_count; ++p) {
        const uint32_t c = s->proxy_source[p], holder = s->proxy_cell[p];
        if (allowed(s, c) != AGES_STREAM_ACTIVATED) continue;
        if (distance_to(s, c, sources[0].position.x, sources[0].position.y) > PROXY_RANGE - 160.0f) continue;
        if (s->failed_at[holder] && env->frame + 1 - s->failed_at[holder] < 120) continue;
        if (s->state[c] != AGES_STREAM_ACTIVATED && s->proxy_state[p] != 2)
            VIOLATION("hole: cell %u is not active and proxy %u is not shown (holder state %u)", c, p, s->state[holder]);
        ++s->covered;
    }
    return AGES_OK;
}

static ages_result checked_frame(ages_cli_env* env, stream_state* s)
{
    const ages_stream_api* api = (const ages_stream_api*)env->system.api;
    TRY(engine_step(env, s, api));

    ages_stream_source sources[2];
    ages_stream_shape shapes[2];
    make_sources(env->frame, sources, shapes);

    ages_stream_frame info;
    memset(&info, 0, sizeof info);
    info.size = sizeof info;
    info.version = 1;
    info.time = env->frame / 60.0;
    info.delta = 1.0f / 60.0f;
    uint32_t jobs = 0;
    TRY(api->update_begin(env->system.ctx, s->world, &info, view(sources, 2, sizeof sources[0]),
                          view(shapes, 2, sizeof shapes[0]), &jobs));
    for (uint32_t k = 4; k-- > 0;) /* as workers would, in any order */
        TRY(api->update_range(env->system.ctx, s->world, (uint32_t)((uint64_t)jobs * k / 4),
                              (uint32_t)((uint64_t)jobs * (k + 1) / 4), k));
    ages_view out;
    memset(&out, 0, sizeof out);
    out.data = s->commands;
    out.count = MAX_COMMANDS;
    out.stride = sizeof s->commands[0];
    ages_stream_frame_result result;
    memset(&result, 0, sizeof result);
    result.size = sizeof result;
    result.version = 1;
    TRY(api->update_end(env->system.ctx, s->world, out, &result));
    s->deferred += result.deferred_count;

    ages_cli_trace(env, s->commands, result.command_count * sizeof s->commands[0]);
    ages_cli_trace(env, &result, sizeof result);

    TRY(execute(env, s, &result));
    TRY(verify(env, s, api, sources, &result));

    if (env->frame == CHECK_FRAME) {
        for (uint32_t op = AGES_STREAM_OP_LOAD; op <= AGES_STREAM_OP_PROXY_HIDE; ++op)
            if (!s->ops[op]) VIOLATION("op %u never happened", op);
        if (!s->failures || !s->covered || !s->held_by_proxy || s->deferred)
            VIOLATION("failures %llu, covered %llu, held %llu, deferred %llu", (unsigned long long)s->failures,
                      (unsigned long long)s->covered, (unsigned long long)s->held_by_proxy,
                      (unsigned long long)s->deferred);
    }
    return AGES_OK;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    stream_state* s = (stream_state*)state;
    const ages_result r = checked_frame(env, s);
    if (r >= 0) ++s->frames_checked;
    return r;
}

static void teardown(ages_cli_env* env, void* state)
{
    stream_state* s = (stream_state*)state;
    printf("stream: %u cells, %u proxies, %u frames; load %llu, activate %llu, deactivate %llu, unload %llu, "
           "warmup %llu, show %llu, hide %llu, failed %llu, trace %016llx\n",
           s->cell_count, s->proxy_count, env->frame + 1, (unsigned long long)s->ops[AGES_STREAM_OP_LOAD],
           (unsigned long long)s->ops[AGES_STREAM_OP_ACTIVATE], (unsigned long long)s->ops[AGES_STREAM_OP_DEACTIVATE],
           (unsigned long long)s->ops[AGES_STREAM_OP_UNLOAD], (unsigned long long)s->ops[AGES_STREAM_OP_PROXY_WARMUP],
           (unsigned long long)s->ops[AGES_STREAM_OP_PROXY_SHOW], (unsigned long long)s->ops[AGES_STREAM_OP_PROXY_HIDE],
           (unsigned long long)s->failures, (unsigned long long)env->trace);
    if (s->frames_checked == env->frame + 1)
        printf("AGES-PASS ws-a.3-scenario %u frames held every invariant (%llu coverage checks, %llu hides "
               "behind a ready proxy)\n",
               s->frames_checked, (unsigned long long)s->covered, (unsigned long long)s->held_by_proxy);
    else printf("AGES-FAIL ws-a.3-scenario stopped at frame %u\n", env->frame);
    free(s->layout);
    s->layout = NULL;
}

const ages_cli_scenario ages_cli_scenario_stream = {
    "stream", 0, sizeof(stream_state), assets, setup, frame, teardown,
};
