// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// envq_harness.h - what the envq scenarios and tests share: template and listener
// builders in metres, and the host side of the query round loop against the toy
// world. Uses only the public C API.
#ifndef AGES_ENVQ_TEST_HARNESS_H
#define AGES_ENVQ_TEST_HARNESS_H

#include <stdint.h>
#include <string.h>

#include "ages/ages_envq.h"
#include "../epic/include/ages/epic/ages_envq_defs.h"
#include "envq_toyworld.h"

#define ENVQ_H_PI 3.14159265358979323846
#define ENVQ_H_CTX_THREAT 16u /* host context ids used by the harness */
#define ENVQ_H_CTX_SPOTS  17u

/* ---- template building -------------------------------------------------------- */
static inline ages_envq_value envq_h_val(float v)
{
    ages_envq_value out = {v, 0};
    return out;
}

static inline ages_envq_value envq_h_param(float fallback, const char* name)
{
    ages_envq_value out = {fallback, ages_name_id(name)};
    return out;
}

/* A length in metres, in host units. */
static inline ages_envq_value envq_h_len(const ages_space* s, double metres) { return envq_h_val(envq_toy_len(s, metres)); }

static inline ages_envq_direction envq_h_points(uint32_t from, uint32_t to)
{
    ages_envq_direction d = {AGES_ENVQ_DIR_TWO_POINTS, from, to, AGES_ENVQ_CTX_NONE};
    return d;
}

static inline ages_envq_direction envq_h_facing(uint32_t context)
{
    ages_envq_direction d = {AGES_ENVQ_DIR_ROTATION, AGES_ENVQ_CTX_NONE, AGES_ENVQ_CTX_NONE, context};
    return d;
}

/* extent and projection ranges in metres */
static inline ages_envq_trace envq_h_trace(const ages_space* s, int mode, int shape, double extent_m, double down_m,
                                           double up_m)
{
    ages_envq_trace t;
    memset(&t, 0, sizeof t);
    t.mode = mode;
    t.shape = shape;
    t.extent_x = t.extent_y = t.extent_z = envq_toy_len(s, extent_m);
    t.project_down = envq_toy_len(s, down_m);
    t.project_up = envq_toy_len(s, up_m);
    return t;
}

static inline ages_envq_generator_desc envq_h_gen(const ages_space* s, int kind, int item_type, uint32_t center)
{
    ages_envq_generator_desc g;
    memset(&g, 0, sizeof g);
    g.kind = kind;
    g.item_type = item_type;
    g.flags = AGES_ENVQ_GEN_AUTO_SORT_TESTS;
    g.center = center;
    g.arc = envq_h_facing(AGES_ENVQ_CTX_QUERIER);
    g.projection = envq_h_trace(s, AGES_ENVQ_TRACE_NONE, AGES_ENVQ_SHAPE_LINE, 0.5, 2.0, 2.0);
    g.trace = envq_h_trace(s, AGES_ENVQ_TRACE_NAVIGATION, AGES_ENVQ_SHAPE_LINE, 0.1, 2.0, 2.0);
    return g;
}

static inline ages_envq_generator_desc envq_h_grid(const ages_space* s, uint32_t center, double half_m, double spacing_m)
{
    ages_envq_generator_desc g = envq_h_gen(s, AGES_ENVQ_GEN_SIMPLE_GRID, AGES_ENVQ_ITEM_POINT, center);
    g.v[0] = envq_h_len(s, half_m);
    g.v[1] = envq_h_len(s, spacing_m);
    return g;
}

static inline ages_envq_generator_desc envq_h_pathing_grid(const ages_space* s, uint32_t center, double half_m,
                                                           double spacing_m)
{
    ages_envq_generator_desc g = envq_h_grid(s, center, half_m, spacing_m);
    g.kind = AGES_ENVQ_GEN_PATHING_GRID;
    g.v[2] = envq_h_val(1.0f); /* path to item */
    g.v[3] = envq_h_val(1.5f);
    g.projection = envq_h_trace(s, AGES_ENVQ_TRACE_NAVIGATION, AGES_ENVQ_SHAPE_LINE, 0.5, 2.0, 2.0);
    return g;
}

static inline ages_envq_generator_desc envq_h_donut(const ages_space* s, uint32_t center, double inner_m, double outer_m,
                                                    int rings, int points)
{
    ages_envq_generator_desc g = envq_h_gen(s, AGES_ENVQ_GEN_DONUT, AGES_ENVQ_ITEM_POINT, center);
    g.spacing = AGES_ENVQ_SPACING_BY_NUMBER_OF_POINTS;
    g.v[0] = envq_h_len(s, inner_m);
    g.v[1] = envq_h_len(s, outer_m);
    g.v[2] = envq_h_val((float)rings);
    g.v[3] = envq_h_val((float)points);
    g.v[4] = envq_h_len(s, 0.5);
    g.v[5] = envq_h_val((float)(2.0 * ENVQ_H_PI));
    g.projection = envq_h_trace(s, AGES_ENVQ_TRACE_NAVIGATION, AGES_ENVQ_SHAPE_LINE, 0.5, 2.0, 2.0);
    return g;
}

static inline ages_envq_test_desc envq_h_test(int kind, int purpose)
{
    ages_envq_test_desc t;
    memset(&t, 0, sizeof t);
    t.kind = kind;
    t.purpose = purpose;
    t.filter_type = AGES_ENVQ_FILTER_RANGE;
    t.cost = AGES_ENVQ_COST_DEFAULT;
    t.score_equation = AGES_ENVQ_SCORE_LINEAR;
    t.context = AGES_ENVQ_CTX_QUERIER;
    t.bool_value = envq_h_val(1.0f);
    t.scoring_factor = envq_h_val(1.0f);
    t.line_a = envq_h_points(AGES_ENVQ_CTX_QUERIER, AGES_ENVQ_CTX_ITEM);
    t.line_b = envq_h_facing(AGES_ENVQ_CTX_QUERIER);
    return t;
}

/* Keeps (want_hit = 1) items whose line to `context` is blocked, or the ones
 * with a clear line (0). Heights are metres above the item and the context. */
static inline ages_envq_test_desc envq_h_trace_test(const ages_space* s, uint32_t context, int want_hit,
                                                    double item_height_m, double context_height_m)
{
    ages_envq_test_desc t = envq_h_test(AGES_ENVQ_TEST_TRACE, AGES_ENVQ_PURPOSE_FILTER);
    t.filter_type = AGES_ENVQ_FILTER_MATCH;
    t.context = context;
    t.bool_value = envq_h_val(want_hit ? 1.0f : 0.0f);
    t.v[0] = envq_h_val(0.0f);
    t.v[1] = envq_h_len(s, item_height_m);
    t.v[2] = envq_h_len(s, context_height_m);
    t.trace = envq_h_trace(s, AGES_ENVQ_TRACE_GEOMETRY_BY_CHANNEL, AGES_ENVQ_SHAPE_LINE, 0.0, 0.0, 0.0);
    return t;
}

static inline ages_envq_test_desc envq_h_distance_test(int purpose, int mode, uint32_t context, float factor)
{
    ages_envq_test_desc t = envq_h_test(AGES_ENVQ_TEST_DISTANCE, purpose);
    t.mode = mode;
    t.context = context;
    t.scoring_factor = envq_h_val(factor);
    return t;
}

typedef struct envq_h_template {
    ages_envq_generator_desc gens[4];
    ages_envq_test_desc      tests[16];
    ages_envq_option_desc    options[4];
    ages_envq_template_desc  desc;
} envq_h_template;

/* One option: gens[0] with the first `test_count` tests. Extra generators (for
 * composites) count in generator_count. Call after filling the arrays. */
static inline const ages_envq_template_desc* envq_h_finish(envq_h_template* t, uint32_t generator_count,
                                                          uint32_t test_count, const char* name)
{
    if (t->desc.option_count == 0) {
        t->desc.option_count = 1;
        t->options[0].generator = 0;
        t->options[0].first_test = 0;
        t->options[0].test_count = test_count;
    }
    t->desc.size = sizeof t->desc;
    t->desc.version = AGES_ENVQ_TEMPLATE_DESC_VERSION;
    t->desc.generator_count = generator_count;
    t->desc.test_count = test_count;
    t->desc.options = t->options;
    t->desc.generators = t->gens;
    t->desc.tests = t->tests;
    t->desc.name = name;
    return &t->desc;
}

/* "cover": a navigation-projected donut around the querier, keeping points hidden
 * from the threat, preferring near ones on the far side. */
static inline const ages_envq_template_desc* envq_h_cover(const ages_space* s, envq_h_template* t)
{
    memset(t, 0, sizeof *t);
    t->gens[0] = envq_h_donut(s, AGES_ENVQ_CTX_QUERIER, 2.0, 8.0, 3, 8);
    t->tests[0] = envq_h_trace_test(s, ENVQ_H_CTX_THREAT, 1, 1.0, 1.5);
    t->tests[1] = envq_h_distance_test(AGES_ENVQ_PURPOSE_SCORE, AGES_ENVQ_DISTANCE_3D, AGES_ENVQ_CTX_QUERIER, 1.0f);
    t->tests[1].score_equation = AGES_ENVQ_SCORE_INVERSE_LINEAR;
    t->tests[2] = envq_h_test(AGES_ENVQ_TEST_DOT, AGES_ENVQ_PURPOSE_SCORE);
    t->tests[2].mode = AGES_ENVQ_DOT_2D;
    t->tests[2].line_a = envq_h_points(AGES_ENVQ_CTX_QUERIER, AGES_ENVQ_CTX_ITEM);
    t->tests[2].line_b = envq_h_points(AGES_ENVQ_CTX_QUERIER, ENVQ_H_CTX_THREAT);
    t->tests[2].scoring_factor = envq_h_val(-1.0f);
    return envq_h_finish(t, 1, 3, "harness cover");
}

/* "flee": the reachable points of a pathing grid, within a path length, far from
 * the threat. */
static inline const ages_envq_template_desc* envq_h_flee(const ages_space* s, envq_h_template* t)
{
    memset(t, 0, sizeof *t);
    t->gens[0] = envq_h_pathing_grid(s, AGES_ENVQ_CTX_QUERIER, 8.0, 2.0);
    t->tests[0] = envq_h_test(AGES_ENVQ_TEST_PATHFINDING, AGES_ENVQ_PURPOSE_FILTER_AND_SCORE);
    t->tests[0].mode = AGES_ENVQ_PATH_LENGTH;
    t->tests[0].filter_type = AGES_ENVQ_FILTER_MAXIMUM;
    t->tests[0].float_max = envq_h_len(s, 12.0);
    t->tests[0].score_equation = AGES_ENVQ_SCORE_INVERSE_LINEAR;
    t->tests[0].v[0] = envq_h_val(1.0f); /* path from the context */
    t->tests[0].v[1] = envq_h_val(1.0f); /* skip unreachable */
    t->tests[1] = envq_h_distance_test(AGES_ENVQ_PURPOSE_SCORE, AGES_ENVQ_DISTANCE_2D, ENVQ_H_CTX_THREAT, 2.0f);
    return envq_h_finish(t, 1, 2, "harness flee");
}

/* ---- perception ----------------------------------------------------------------- */
/* Sight 30 m / 35 m / 90 degrees against enemies, hearing 30 m from anyone. */
static inline ages_envq_listener_config envq_h_listener_config(const ages_space* s, float max_age)
{
    ages_envq_listener_config c;
    memset(&c, 0, sizeof c);
    c.size = sizeof c;
    c.version = AGES_ENVQ_LISTENER_CONFIG_VERSION;
    c.dominant_sense = AGES_ENVQ_SENSE_SIGHT;
    c.flags = AGES_ENVQ_LISTENER_FORGET_STALE;
    for (uint32_t i = 0; i < AGES_ENVQ_SENSE_COUNT; ++i) {
        c.senses[i].enabled = 1;
        c.senses[i].affiliation = AGES_ENVQ_DETECT_ALL;
        c.senses[i].max_age = max_age;
        c.senses[i].auto_success_range = -1.0f;
    }
    ages_envq_sense_config* sight = &c.senses[AGES_ENVQ_SENSE_SIGHT];
    sight->affiliation = AGES_ENVQ_DETECT_ENEMIES;
    sight->range = envq_toy_len(s, 30.0);
    sight->lose_range = envq_toy_len(s, 35.0);
    sight->peripheral_half_angle = (float)(ENVQ_H_PI * 0.5);
    c.senses[AGES_ENVQ_SENSE_HEARING].range = envq_toy_len(s, 30.0);
    return c;
}

/* ---- the host side of the query protocol ---------------------------------------- */
typedef struct envq_h_loop {
    const ages_envq_api* api;
    ages_plugin_ctx*     ctx;
    envq_toy_world*      toy;
    ages_envq_world      world;
    uint32_t capacity;    /* requests per slot per round */
    uint32_t rounds;      /* most rounds per frame, 0 = until no requests */
    uint32_t item_budget; /* 0 = unlimited */
    uint32_t jobs;        /* >1: split the slots and step the parts last first */
    uint32_t drop;        /* nonzero: every second round's requests are not answered */
    uint32_t max_slots;   /* size of the arrays below / capacity */
    ages_envq_host_request* requests; /* max_slots * capacity */
    ages_envq_host_result*  results;  /* max_slots * capacity */
    uint32_t*               counts;   /* max_slots */
    /* statistics */
    uint64_t frames, step_rounds, request_total, dropped_rounds;
    uint32_t round_counter;
} envq_h_loop;

/* One frame: begin, rounds, end. `on_step` (optional) sees the slot count and
 * counts after each round. Returns the first error; *out_finished counts. */
static inline ages_result envq_h_query_frame(envq_h_loop* l, uint32_t* out_finished,
                                             void (*on_round)(void*, const envq_h_loop*, uint32_t slots), void* user)
{
    uint32_t slots = 0;
    ages_result r = l->api->query_frame_begin(l->ctx, l->world, &slots);
    if (r < 0) return r;
    if (slots > l->max_slots) return AGES_ERR_BUFFER_TOO_SMALL;
    ++l->frames;
    ages_envq_step_packet p;
    memset(&p, 0, sizeof p);
    p.size = sizeof p;
    p.version = AGES_ENVQ_STEP_PACKET_VERSION;
    p.world = l->world;
    p.request_capacity = l->capacity;
    p.item_budget = l->item_budget;
    p.requests.data = l->requests;
    p.requests.count = (uint64_t)slots * l->capacity;
    p.requests.stride = sizeof *l->requests;
    p.request_counts.data = l->counts;
    p.request_counts.count = slots;
    p.request_counts.stride = sizeof *l->counts;
    p.results.data = l->results;
    p.results.count = (uint64_t)slots * l->capacity;
    p.results.stride = sizeof *l->results;
    for (uint32_t round = 0; slots > 0 && (l->rounds == 0 || round < l->rounds); ++round) {
        p.round = round;
        const uint32_t jobs = l->jobs > 1 ? l->jobs : 1;
        for (uint32_t j = jobs; j-- > 0;) {
            const uint32_t begin = (uint32_t)((uint64_t)slots * j / jobs);
            const uint32_t end = (uint32_t)((uint64_t)slots * (j + 1) / jobs);
            if (begin == end) continue;
            r = l->api->query_step_range(l->ctx, &p, begin, end);
            if (r < 0) return r;
        }
        uint64_t total = 0;
        for (uint32_t s = 0; s < slots; ++s) {
            if (l->counts[s] > l->capacity) return AGES_ERR_INTERNAL;
            total += l->counts[s];
        }
        if (on_round) on_round(user, l, slots);
        if (total == 0) break;
        ++l->step_rounds;
        l->request_total += total;
        if (l->drop && (++l->round_counter & 1u) == 0) { /* the host runs out of time */
            ++l->dropped_rounds;
            break;
        }
        for (uint32_t s = 0; s < slots; ++s)
            envq_toy_answer(l->toy, l->requests + (size_t)s * l->capacity, l->counts[s],
                            l->results + (size_t)s * l->capacity);
    }
    uint32_t finished = 0;
    r = l->api->query_frame_end(l->ctx, l->world, &finished);
    if (out_finished) *out_finished = finished;
    return r;
}

#endif
