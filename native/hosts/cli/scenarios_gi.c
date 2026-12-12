/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Dynamic GI as a host drives it: a camera walking through a field of boxes
 * that move, disappear and come back, with camera cuts, recaptures and settings
 * changes.
 *
 * A hot swap rebuilds the atlas and the probes (the state holds the scene, not
 * the caches), so allocation order, capture lists and probe indices differ
 * afterwards by design. The trace therefore holds only what the scene and the
 * camera alone decide: cards wanted, clipmap placement, settings and card
 * generation. The atlas and index invariants are checked every frame instead. */
#include <math.h>
#include <string.h>

#include "ages/ages_gi.h"
#include "scenarios.h"

#define TRY(call)                    \
    do {                             \
        const ages_result r_ = call; \
        if (r_ < 0) return r_;       \
    } while (0)

#define GI_BOXES 24u
#define GI_CARDS 1024u
#define GI_PROBES 512u
#define GI_CLIPMAPS 3u
#define GI_GRID 16u
#define GI_CELLS (GI_CLIPMAPS * GI_GRID * GI_GRID * GI_GRID)

/* A unit box wound so that cross(e1, e2) points outwards. */
static const ages_vec3 box_positions[8] = {{-.5f, -.5f, -.5f}, {.5f, -.5f, -.5f}, {-.5f, .5f, -.5f}, {.5f, .5f, -.5f},
                                           {-.5f, -.5f, .5f},  {.5f, -.5f, .5f},  {-.5f, .5f, .5f},  {.5f, .5f, .5f}};
static const uint32_t box_indices[36] = {0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5, 0, 1, 5, 0, 5, 4,
                                         2, 6, 7, 2, 7, 3, 0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6};

typedef struct gi_host {
    ages_gi_scene scene;
    ages_gi_view view;
    ages_gi_mesh mesh;
    ages_gi_instance boxes[GI_BOXES];
    /* the frame's records */
    ages_gi_gpu_card cards[GI_CARDS];
    ages_gi_capture_request captures[GI_CARDS];
    uint32_t direct[GI_CARDS], indirect[GI_CARDS];
    ages_gi_gpu_clipmap clipmaps[AGES_GI_MAX_CLIPMAPS];
    uint32_t indirection[GI_CELLS];
    ages_gi_gpu_probe probes[GI_PROBES];
    uint32_t traces[GI_PROBES];
} gi_host;

/* Scene (forward, right, up) in metres -> host units. */
static ages_vec3 scene_point(const ages_space* s, double forward, double right, double up)
{
    const double k = 1.0 / (double)s->meters_per_unit;
    ages_vec3 v;
    v.x = (float)((forward * s->forward.x + right * s->right.x + up * s->up.x) * k);
    v.y = (float)((forward * s->forward.y + right * s->right.y + up * s->up.y) * k);
    v.z = (float)((forward * s->forward.z + right * s->right.z + up * s->up.z) * k);
    return v;
}

static ages_gi_instance_desc box_desc(const ages_space* s, ages_gi_mesh mesh, uint32_t i, uint32_t frame)
{
    const float size = (1.0f + (float)(i % 4u)) / s->meters_per_unit;
    ages_gi_instance_desc d;
    memset(&d, 0, sizeof(d));
    d.mesh = mesh;
    d.transform.pos = scene_point(s, 5.0 * (double)(i % 6u) + sin(0.02 * (double)frame + (double)i),
                                  6.0 * (double)(i / 6u) - 9.0, 0.5 * (double)(i % 3u));
    d.transform.rot.w = 1.0f;
    d.transform.scale.x = d.transform.scale.y = d.transform.scale.z = size;
    return d;
}

static ages_result make_settings(ages_cli_env* env, uint32_t atlas, ages_gi_settings* s)
{
    const ages_gi_api* api = (const ages_gi_api*)env->system.api;
    const float k = 1.0f / env->space->meters_per_unit;
    memset(s, 0, sizeof(*s));
    s->size = sizeof(*s);
    s->version = AGES_GI_SETTINGS_VERSION;
    TRY(api->default_settings(env->system.ctx, s));
    s->atlas_width = s->atlas_height = atlas;
    s->max_cards = GI_CARDS;
    s->clipmap_count = GI_CLIPMAPS;
    s->grid_resolution = GI_GRID;
    s->max_probes = GI_PROBES;
    s->probe_traces_per_frame = 64;
    s->card_max_distance = 60.0f * k;
    s->card_density = 100.0f / k;
    s->probe_cell_size = 1.0f * k;
    return AGES_OK;
}

static ages_result build_cards(ages_cli_env* env, ages_gi_card* cards, uint32_t* count)
{
    const ages_gi_api* api = (const ages_gi_api*)env->system.api;
    ages_gi_card_build_desc desc;
    memset(&desc, 0, sizeof(desc));
    desc.size = sizeof(desc);
    desc.version = AGES_GI_CARD_BUILD_VERSION;
    const ages_cview positions = {box_positions, 8, sizeof(box_positions[0]), 0};
    const ages_cview indices = {box_indices, 36, sizeof(box_indices[0]), 0};
    const ages_view out = {cards, AGES_GI_MAX_CARDS_PER_MESH, sizeof(cards[0]), 0};
    return api->cards_build(env->system.ctx, &desc, &positions, &indices, &out, count);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    gi_host* h = (gi_host*)state;
    const ages_gi_api* api = (const ages_gi_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;

    ages_gi_card cards[AGES_GI_MAX_CARDS_PER_MESH];
    uint32_t count = 0;
    TRY(build_cards(env, cards, &count));
    const ages_cview card_view = {cards, count, sizeof(cards[0]), 0};
    TRY(api->mesh_register(ctx, &card_view, &h->mesh));
    TRY(api->scene_create(ctx, &h->scene));
    for (uint32_t i = 0; i < GI_BOXES; ++i) {
        const ages_gi_instance_desc d = box_desc(env->space, h->mesh, i, 0);
        TRY(api->instances_create(ctx, h->scene, &d, 1, &h->boxes[i]));
    }
    ages_gi_settings s;
    TRY(make_settings(env, 2048, &s));
    return api->view_create(ctx, h->scene, &s, &h->view);
}

/* What a game would change while running. */
static ages_result edit(ages_cli_env* env, gi_host* h)
{
    const ages_gi_api* api = (const ages_gi_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const uint32_t frame = env->frame;

    ages_gi_instance_update updates[GI_BOXES / 2];
    for (uint32_t i = 0; i < GI_BOXES / 2; ++i) {
        updates[i].instance = h->boxes[i];
        updates[i].transform = box_desc(env->space, h->mesh, i, frame).transform;
    }
    TRY(api->instances_update(ctx, updates, GI_BOXES / 2));
    if (frame % 90u == 45u) {
        const uint32_t i = (frame / 90u) % GI_BOXES;
        const ages_gi_instance_desc d = box_desc(env->space, h->mesh, i, frame);
        TRY(api->instances_destroy(ctx, &h->boxes[i], 1));
        TRY(api->instances_create(ctx, h->scene, &d, 1, &h->boxes[i]));
    }
    if (frame % 300u == 150u) {
        ages_gi_settings s;
        TRY(make_settings(env, (frame / 300u) % 2u ? 2048u : 1024u, &s));
        TRY(api->view_set_settings(ctx, h->view, &s));
    }
    return AGES_OK;
}

static int rects_overlap(const ages_gi_gpu_card* a, const ages_gi_gpu_card* b)
{
    const uint32_t ax = a->atlas_xy & 0xFFFFu, ay = a->atlas_xy >> 16, aw = a->atlas_size & 0xFFFFu,
                   ah = a->atlas_size >> 16;
    const uint32_t bx = b->atlas_xy & 0xFFFFu, by = b->atlas_xy >> 16, bw = b->atlas_size & 0xFFFFu,
                   bh = b->atlas_size >> 16;
    return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}

static ages_result check(const gi_host* h, const ages_gi_frame_counts* c)
{
    for (uint32_t i = 0; i < c->card_count; ++i) {
        if (!(h->cards[i].flags & AGES_GI_CARD_VALID)) continue;
        for (uint32_t j = i + 1; j < c->card_count; ++j)
            if ((h->cards[j].flags & AGES_GI_CARD_VALID) && rects_overlap(&h->cards[i], &h->cards[j]))
                return AGES_ERR_STATE;
    }
    for (uint32_t i = 0; i < c->capture_count; ++i)
        if (h->captures[i].card_index >= c->card_count) return AGES_ERR_STATE;
    for (uint32_t i = 0; i < c->direct_count; ++i)
        if (h->direct[i] >= c->card_count) return AGES_ERR_STATE;
    for (uint32_t i = 0; i < c->indirect_count; ++i)
        if (h->indirect[i] >= c->card_count) return AGES_ERR_STATE;
    for (uint32_t i = 0; i < c->indirection_count; ++i)
        if (h->indirection[i] != AGES_GI_INVALID_INDEX && h->indirection[i] >= c->probe_count) return AGES_ERR_STATE;
    for (uint32_t i = 0; i < c->probe_trace_count; ++i)
        if (h->traces[i] >= c->probe_count) return AGES_ERR_STATE;
    return AGES_OK;
}

static ages_result frame_step(ages_cli_env* env, void* state)
{
    gi_host* h = (gi_host*)state;
    const ages_gi_api* api = (const ages_gi_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const uint32_t frame = env->frame;

    TRY(edit(env, h));

    ages_gi_frame_input in;
    memset(&in, 0, sizeof(in));
    in.size = sizeof(in);
    in.version = AGES_GI_FRAME_VERSION;
    /* Walk back and forth through the field; a cut jumps sideways. */
    const ages_vec3 eye = scene_point(env->space, 15.0 + 25.0 * sin(0.006 * (double)frame),
                                      (frame / 250u) % 2u ? 8.0 : -2.0, 2.0);
    in.camera_position[0] = eye.x;
    in.camera_position[1] = eye.y;
    in.camera_position[2] = eye.z;
    in.frame_index = frame;
    if (frame % 250u == 0) in.flags |= AGES_GI_FRAME_CAMERA_CUT;
    if (frame % 400u == 200u) in.flags |= AGES_GI_FRAME_RECAPTURE_ALL;

    ages_gi_frame_counts counts;
    memset(&counts, 0, sizeof(counts));
    counts.size = sizeof(counts);
    counts.version = AGES_GI_FRAME_VERSION;
    TRY(api->view_update(ctx, h->view, &in, 0, &counts));

    ages_gi_frame_buffers b;
    memset(&b, 0, sizeof(b));
    b.size = sizeof(b);
    b.version = AGES_GI_FRAME_VERSION;
    const ages_view cards = {h->cards, GI_CARDS, sizeof(h->cards[0]), 0};
    const ages_view captures = {h->captures, GI_CARDS, sizeof(h->captures[0]), 0};
    const ages_view direct = {h->direct, GI_CARDS, sizeof(h->direct[0]), 0};
    const ages_view indirect = {h->indirect, GI_CARDS, sizeof(h->indirect[0]), 0};
    const ages_view clipmaps = {h->clipmaps, AGES_GI_MAX_CLIPMAPS, sizeof(h->clipmaps[0]), 0};
    const ages_view indirection = {h->indirection, GI_CELLS, sizeof(h->indirection[0]), 0};
    const ages_view probes = {h->probes, GI_PROBES, sizeof(h->probes[0]), 0};
    const ages_view traces = {h->traces, GI_PROBES, sizeof(h->traces[0]), 0};
    b.cards = cards;
    b.captures = captures;
    b.direct = direct;
    b.indirect = indirect;
    b.clipmaps = clipmaps;
    b.indirection = indirection;
    b.probes = probes;
    b.probe_traces = traces;
    TRY(api->view_write(ctx, h->view, &b));
    TRY(check(h, &counts));

    ages_gi_view_stats stats;
    memset(&stats, 0, sizeof(stats));
    stats.size = sizeof(stats);
    stats.version = AGES_GI_FRAME_VERSION;
    TRY(api->view_stats(ctx, h->view, &stats));
    ages_cli_trace(env, &stats.cards_wanted, sizeof(stats.cards_wanted));
    ages_cli_trace(env, &counts.clipmap_count, sizeof(counts.clipmap_count));
    ages_cli_trace(env, h->clipmaps, (uint64_t)counts.clipmap_count * sizeof(h->clipmaps[0]));

    if (frame % 64u == 0) {
        ages_gi_card built[AGES_GI_MAX_CARDS_PER_MESH];
        uint32_t count = 0;
        TRY(build_cards(env, built, &count));
        ages_cli_trace(env, built, (uint64_t)count * sizeof(built[0]));
        ages_gi_settings s;
        memset(&s, 0, sizeof(s));
        s.size = sizeof(s);
        s.version = AGES_GI_SETTINGS_VERSION;
        TRY(api->view_get_settings(ctx, h->view, &s));
        ages_cli_trace(env, &s, sizeof(s));
    }
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_gi = {
    "gi", 0, sizeof(gi_host), 0, setup, frame_step, 0,
};
