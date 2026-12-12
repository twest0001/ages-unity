// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Shared by the envq protocol, space and fuzz ctests: a plugin instance in any
// ages_space over the toy world, one template case per generator and per test,
// and a runner that collects everything a query reports.
// Not covered by the cases: the tags test (needs a compiled tag query blob) and
// the perceived generator, which needs a listener that has sensed something
// (test_envq_space.cpp runs it after its senses).
#pragma once

#include <math.h>
#include <string.h>

#include <vector>

#include "envq_harness.h"
#include "systems/sobj/tests/test_host.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace envqt {

constexpr uint32_t kSlots = 8;
constexpr uint32_t kMaxCapacity = 256;
constexpr uint32_t kMaxResults = 1024;
constexpr double kPi = ENVQ_H_PI;

inline ages_space make_space(ages_vec3 up, ages_vec3 forward, ages_vec3 right, int32_t handedness, float meters_per_unit)
{
    ages_space s = {};
    s.size = sizeof s;
    s.version = AGES_SPACE_VERSION;
    s.up = up;
    s.forward = forward;
    s.right = right;
    s.handedness = handedness;
    s.meters_per_unit = meters_per_unit;
    return s;
}

// Z-up metres right-handed: the reference the others are compared with.
inline ages_space space_ref()
{
    return make_space(ages_vec3{0, 0, 1}, ages_vec3{1, 0, 0}, ages_vec3{0, -1, 0}, AGES_HANDED_RIGHT, 1.0f);
}
inline ages_space space_zup_cm_left()
{
    return make_space(ages_vec3{0, 0, 1}, ages_vec3{1, 0, 0}, ages_vec3{0, 1, 0}, AGES_HANDED_LEFT, 0.01f);
}
inline ages_space space_yup_m_left()
{
    return make_space(ages_vec3{0, 1, 0}, ages_vec3{0, 0, 1}, ages_vec3{1, 0, 0}, AGES_HANDED_LEFT, 1.0f);
}
inline ages_space space_yup_m_right()
{
    return make_space(ages_vec3{0, 1, 0}, ages_vec3{0, 0, -1}, ages_vec3{1, 0, 0}, AGES_HANDED_RIGHT, 1.0f);
}

struct Fixture {
    ages_space space;
    ages_host_api host;
    const ages_plugin_desc* desc = nullptr;
    const ages_envq_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    ages_envq_world world = {};
    std::vector<envq_toy_world> toy;
    std::vector<ages_envq_host_request> requests;
    std::vector<ages_envq_host_result> results;
    std::vector<uint32_t> counts;
    envq_h_loop loop;

    explicit Fixture(const ages_space& s)
        : space(s), host(*test::host()), toy(1), requests(kSlots * kMaxCapacity), results(kSlots * kMaxCapacity),
          counts(kSlots)
    {
        host.space = &space;
        memset(&loop, 0, sizeof loop);
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc != nullptr);
        if (!desc) return;
        CHECK(desc->init(&host, &ctx) == AGES_OK);
        api = static_cast<const ages_envq_api*>(desc->api);
        envq_toy_build_arena(&toy[0], &space);
    }
    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;
    ~Fixture()
    {
        if (ctx) desc->shutdown(ctx);
    }

    bool ready() const { return ctx != nullptr; }

    ages_envq_entity_desc entity(uint64_t id, double f, double r, double yaw, uint32_t team) const
    {
        ages_envq_entity_desc e;
        memset(&e, 0, sizeof e);
        e.id = id;
        e.pos = envq_toy_pos(&space, f, r, 0.0);
        e.team = team;
        e.rot = envq_toy_yaw(&space, yaw);
        e.sight_offset = envq_toy_dir(&space, 0.0, 0.0, envq_toy_len(&space, 1.2));
        return e;
    }

    // The world every query case runs in: a querier, a threat and eight props.
    ages_result populate()
    {
        ages_envq_world_desc d;
        memset(&d, 0, sizeof d);
        d.size = sizeof d;
        d.version = AGES_ENVQ_WORLD_DESC_VERSION;
        d.cell_size = envq_toy_len(&space, 4.0);
        d.seed = 7;
        d.sight_channel = ENVQ_TOY_SIGHT_CHANNEL;
        ages_result r = api->world_create(ctx, &d, &world);
        if (r < 0) return r;
        std::vector<ages_envq_entity_desc> e;
        e.push_back(entity(1, 0.0, 0.0, 0.0, 1));
        e.push_back(entity(2, 9.0, 2.0, kPi, 2));
        for (uint32_t i = 0; i < 8; ++i) {
            ages_envq_entity_desc p = entity(10 + i, -7.0 + 2.0 * i, 3.0 - 1.0 * i, kPi * 0.25 * i, 1);
            p.category = ages_name_id("prop");
            e.push_back(p);
        }
        return api->entities_upsert(ctx, world, e.data(), (uint32_t)e.size());
    }
};

// ---- template cases -----------------------------------------------------------
typedef void (*BuildFn)(const ages_space*, envq_h_template*);

struct Case {
    const char* name;
    BuildFn build;
};

// One generator scored by horizontal distance to the threat.
inline void with_generator(const ages_envq_generator_desc& g, envq_h_template* t)
{
    memset(t, 0, sizeof *t);
    t->gens[0] = g;
    t->tests[0] = envq_h_distance_test(AGES_ENVQ_PURPOSE_SCORE, AGES_ENVQ_DISTANCE_2D, ENVQ_H_CTX_THREAT, 1.0f);
    envq_h_finish(t, 1, 1, "generator case");
}

// One test on a 5 x 5 grid.
inline void with_test(const ages_space* s, const ages_envq_test_desc& test, envq_h_template* t)
{
    memset(t, 0, sizeof *t);
    t->gens[0] = envq_h_grid(s, AGES_ENVQ_CTX_QUERIER, 4.0, 2.0);
    t->tests[0] = test;
    envq_h_finish(t, 1, 1, "test case");
}

inline ages_envq_test_desc score_test(int kind, int mode)
{
    ages_envq_test_desc d = envq_h_test(kind, AGES_ENVQ_PURPOSE_SCORE);
    d.mode = mode;
    d.context = ENVQ_H_CTX_THREAT;
    return d;
}

inline ages_envq_test_desc match_test(int kind, bool want)
{
    ages_envq_test_desc d = envq_h_test(kind, AGES_ENVQ_PURPOSE_FILTER);
    d.filter_type = AGES_ENVQ_FILTER_MATCH;
    d.context = ENVQ_H_CTX_THREAT;
    d.bool_value = envq_h_val(want ? 1.0f : 0.0f);
    return d;
}

inline ages_envq_test_desc path_test(int kind, int mode)
{
    ages_envq_test_desc d = mode == AGES_ENVQ_PATH_EXIST ? match_test(kind, true) : score_test(kind, mode);
    d.mode = mode;
    d.context = AGES_ENVQ_CTX_QUERIER;
    d.v[0] = envq_h_val(1.0f);
    d.v[1] = envq_h_val(1.0f);
    d.v[2] = envq_h_val(1.5f);
    return d;
}

#define ENVQT_CASE(name) inline void case_##name(const ages_space* s, envq_h_template* t)

ENVQT_CASE(cover) { envq_h_cover(s, t); }
ENVQT_CASE(flee) { envq_h_flee(s, t); }
ENVQT_CASE(grid) { with_generator(envq_h_grid(s, AGES_ENVQ_CTX_QUERIER, 4.0, 2.0), t); }
ENVQT_CASE(donut) { with_generator(envq_h_donut(s, AGES_ENVQ_CTX_QUERIER, 2.0, 8.0, 3, 8), t); }
ENVQT_CASE(donut_arc_spiral)
{
    ages_envq_generator_desc g = envq_h_donut(s, AGES_ENVQ_CTX_QUERIER, 2.0, 8.0, 3, 6);
    g.flags |= AGES_ENVQ_GEN_DEFINE_ARC | AGES_ENVQ_GEN_SPIRAL;
    g.v[5] = envq_h_val((float)(kPi * 0.5));
    with_generator(g, t);
}
ENVQT_CASE(on_circle)
{
    ages_envq_generator_desc g = envq_h_gen(s, AGES_ENVQ_GEN_ON_CIRCLE, AGES_ENVQ_ITEM_POINT, AGES_ENVQ_CTX_QUERIER);
    g.spacing = AGES_ENVQ_SPACING_BY_NUMBER_OF_POINTS;
    g.v[0] = envq_h_len(s, 6.0);
    g.v[1] = envq_h_len(s, 1.0);
    g.v[2] = envq_h_val(8.0f);
    g.v[3] = envq_h_val((float)(2.0 * kPi));
    with_generator(g, t);
}
ENVQT_CASE(cone)
{
    ages_envq_generator_desc g = envq_h_gen(s, AGES_ENVQ_GEN_CONE, AGES_ENVQ_ITEM_POINT, AGES_ENVQ_CTX_QUERIER);
    g.flags |= AGES_ENVQ_GEN_INCLUDE_CONTEXT;
    g.v[0] = envq_h_len(s, 1.0);
    g.v[1] = envq_h_val((float)(kPi * 0.5));
    g.v[2] = envq_h_val((float)(kPi / 18.0));
    g.v[3] = envq_h_len(s, 5.0);
    with_generator(g, t);
}
ENVQT_CASE(current_location)
{
    with_generator(envq_h_gen(s, AGES_ENVQ_GEN_CURRENT_LOCATION, AGES_ENVQ_ITEM_POINT, AGES_ENVQ_CTX_QUERIER), t);
}
ENVQT_CASE(pathing_grid) { with_generator(envq_h_pathing_grid(s, AGES_ENVQ_CTX_QUERIER, 5.0, 2.0), t); }
ENVQT_CASE(entities)
{
    ages_envq_generator_desc g = envq_h_gen(s, AGES_ENVQ_GEN_ENTITIES, AGES_ENVQ_ITEM_ENTITY, AGES_ENVQ_CTX_QUERIER);
    g.category = (int32_t)ages_name_id("prop");
    g.v[0] = envq_h_val(1.0f);
    g.v[1] = envq_h_len(s, 30.0);
    with_generator(g, t);
}
ENVQT_CASE(context_items)
{
    with_generator(envq_h_gen(s, AGES_ENVQ_GEN_CONTEXT_ITEMS, AGES_ENVQ_ITEM_POINT, ENVQ_H_CTX_SPOTS), t);
}
ENVQT_CASE(composite)
{
    memset(t, 0, sizeof *t);
    t->gens[0] = envq_h_gen(s, AGES_ENVQ_GEN_COMPOSITE, AGES_ENVQ_ITEM_POINT, AGES_ENVQ_CTX_QUERIER);
    t->gens[0].first_child = 1;
    t->gens[0].child_count = 2;
    t->gens[1] = envq_h_donut(s, AGES_ENVQ_CTX_QUERIER, 2.0, 6.0, 2, 6);
    t->gens[2] = envq_h_grid(s, ENVQ_H_CTX_THREAT, 2.0, 2.0);
    t->tests[0] = envq_h_distance_test(AGES_ENVQ_PURPOSE_SCORE, AGES_ENVQ_DISTANCE_3D, AGES_ENVQ_CTX_QUERIER, 1.0f);
    envq_h_finish(t, 3, 1, "composite case");
}
ENVQT_CASE(distance_3d) { with_test(s, score_test(AGES_ENVQ_TEST_DISTANCE, AGES_ENVQ_DISTANCE_3D), t); }
ENVQT_CASE(distance_2d) { with_test(s, score_test(AGES_ENVQ_TEST_DISTANCE, AGES_ENVQ_DISTANCE_2D), t); }
ENVQT_CASE(distance_up) { with_test(s, score_test(AGES_ENVQ_TEST_DISTANCE, AGES_ENVQ_DISTANCE_Z), t); }
ENVQT_CASE(distance_abs_up) { with_test(s, score_test(AGES_ENVQ_TEST_DISTANCE, AGES_ENVQ_DISTANCE_ABS_Z), t); }
ENVQT_CASE(dot_3d) { with_test(s, score_test(AGES_ENVQ_TEST_DOT, AGES_ENVQ_DOT_3D), t); }
ENVQT_CASE(dot_2d) { with_test(s, score_test(AGES_ENVQ_TEST_DOT, AGES_ENVQ_DOT_2D), t); }
ENVQT_CASE(trace) { with_test(s, envq_h_trace_test(s, ENVQ_H_CTX_THREAT, 1, 1.0, 1.5), t); }
ENVQT_CASE(overlap)
{
    ages_envq_test_desc d = match_test(AGES_ENVQ_TEST_OVERLAP, false);
    d.trace = envq_h_trace(s, AGES_ENVQ_TRACE_GEOMETRY_BY_CHANNEL, AGES_ENVQ_OVERLAP_SPHERE, 0.5, 0.0, 0.0);
    d.overlap_offset = envq_toy_dir(s, 0.0, 0.0, envq_toy_len(s, 1.0));
    with_test(s, d, t);
}
ENVQT_CASE(project)
{
    ages_envq_test_desc d = match_test(AGES_ENVQ_TEST_PROJECT, true);
    d.trace = envq_h_trace(s, AGES_ENVQ_TRACE_NAVIGATION, AGES_ENVQ_SHAPE_LINE, 0.5, 2.0, 2.0);
    with_test(s, d, t);
}
ENVQT_CASE(path_exist) { with_test(s, path_test(AGES_ENVQ_TEST_PATHFINDING, AGES_ENVQ_PATH_EXIST), t); }
ENVQT_CASE(path_cost) { with_test(s, path_test(AGES_ENVQ_TEST_PATHFINDING, AGES_ENVQ_PATH_COST), t); }
ENVQT_CASE(path_length) { with_test(s, path_test(AGES_ENVQ_TEST_PATHFINDING, AGES_ENVQ_PATH_LENGTH), t); }
ENVQT_CASE(path_batch) { with_test(s, path_test(AGES_ENVQ_TEST_PATHFINDING_BATCH, AGES_ENVQ_PATH_LENGTH), t); }
ENVQT_CASE(volume)
{
    ages_envq_test_desc d = match_test(AGES_ENVQ_TEST_VOLUME, false);
    d.host_test = 7u; // the toy world's volume set
    with_test(s, d, t);
}
ENVQT_CASE(host_value)
{
    ages_envq_test_desc d = score_test(AGES_ENVQ_TEST_HOST, 0);
    d.host_test = ENVQ_TOY_HOST_FORWARD;
    with_test(s, d, t);
}
ENVQT_CASE(host_bool)
{
    ages_envq_test_desc d = match_test(AGES_ENVQ_TEST_HOST, true);
    d.host_test = ENVQ_TOY_HOST_CHECKER;
    d.flags = AGES_ENVQ_TEST_BOOL_RESULT;
    with_test(s, d, t);
}
#undef ENVQT_CASE

#define ENVQT_ROW(name) {#name, case_##name}
static const Case kCases[] = {
    ENVQT_ROW(cover),          ENVQT_ROW(flee),          ENVQT_ROW(grid),         ENVQT_ROW(donut),
    ENVQT_ROW(donut_arc_spiral), ENVQT_ROW(on_circle),   ENVQT_ROW(cone),         ENVQT_ROW(current_location),
    ENVQT_ROW(pathing_grid),   ENVQT_ROW(entities),      ENVQT_ROW(context_items), ENVQT_ROW(composite),
    ENVQT_ROW(distance_3d),    ENVQT_ROW(distance_2d),   ENVQT_ROW(distance_up),  ENVQT_ROW(distance_abs_up),
    ENVQT_ROW(dot_3d),         ENVQT_ROW(dot_2d),        ENVQT_ROW(trace),        ENVQT_ROW(overlap),
    ENVQT_ROW(project),        ENVQT_ROW(path_exist),    ENVQT_ROW(path_cost),    ENVQT_ROW(path_length),
    ENVQT_ROW(path_batch),     ENVQT_ROW(volume),        ENVQT_ROW(host_value),   ENVQT_ROW(host_bool),
};
#undef ENVQT_ROW
constexpr uint32_t kCaseCount = (uint32_t)(sizeof kCases / sizeof kCases[0]);

// ---- running ------------------------------------------------------------------
struct Outcome {
    int32_t status = -1;
    int32_t results_rc = 0, debug_rc = 0;
    std::vector<ages_envq_result_item> items;
    std::vector<ages_envq_debug_item> debug;
    std::vector<float> values;
};

struct Variant {
    uint32_t capacity, item_budget, jobs, drop;
};

// Runs `queries` instances of one case side by side and collects what each
// reports. The fixture must be populated. Returns false after a failed CHECK.
inline bool run_case(Fixture& fx, BuildFn build, int mode, uint32_t queries, const Variant& v,
                     std::vector<Outcome>* out)
{
    out->assign(queries, Outcome());
    envq_h_template t;
    memset(&t, 0, sizeof t);
    build(&fx.space, &t);
    const uint64_t template_id = 1;
    const ages_result reg = fx.api->template_register(fx.ctx, template_id, &t.desc);
    CHECK(reg == AGES_OK);
    if (reg != AGES_OK) return false;

    ages_envq_context_value ctxv[6];
    memset(ctxv, 0, sizeof ctxv);
    for (uint32_t i = 0; i < 6; ++i) {
        ctxv[i].context = i == 0 ? ENVQ_H_CTX_THREAT : ENVQ_H_CTX_SPOTS;
        ctxv[i].rot.w = 1.0f;
        ctxv[i].pos = i == 0 ? envq_toy_pos(&fx.space, 9.0, 2.0, 0.0)
                             : envq_toy_pos(&fx.space, 1.5 * i - 4.0, 4.0 - 1.25 * i, 0.0);
    }

    std::vector<ages_envq_query> handles(queries);
    for (uint32_t q = 0; q < queries; ++q) {
        ages_envq_run_desc d;
        memset(&d, 0, sizeof d);
        d.size = sizeof d;
        d.version = AGES_ENVQ_RUN_DESC_VERSION;
        d.template_id = template_id;
        d.mode = mode;
        d.flags = AGES_ENVQ_RUN_DEBUG;
        d.querier = q == 0 ? 1 : 0;
        d.querier_pos = envq_toy_pos(&fx.space, 1.25 * q, -1.0 * q, 0.0);
        d.querier_team = 1;
        d.querier_rot = envq_toy_yaw(&fx.space, 0.0);
        d.seed = 99 + q;
        d.context_count = 6;
        d.contexts = ctxv;
        const ages_result r = fx.api->query_run(fx.ctx, fx.world, &d, &handles[q]);
        CHECK(r == AGES_OK);
        if (r != AGES_OK) return false;
    }

    envq_h_loop& l = fx.loop;
    l.api = fx.api;
    l.ctx = fx.ctx;
    l.toy = &fx.toy[0];
    l.world = fx.world;
    l.capacity = v.capacity;
    l.item_budget = v.item_budget;
    l.jobs = v.jobs;
    l.drop = v.drop;
    l.rounds = 100000;
    l.max_slots = kSlots;
    l.requests = fx.requests.data();
    l.results = fx.results.data();
    l.counts = fx.counts.data();

    uint32_t done = 0;
    for (uint32_t frame = 0; frame < 20000 && done < queries; ++frame) {
        uint32_t finished = 0;
        const ages_result r = envq_h_query_frame(&l, &finished, nullptr, nullptr);
        CHECK(r >= 0);
        if (r < 0) return false;
        done += finished;
        ages_envq_query_event events[16];
        uint32_t n = 0;
        do {
            CHECK(fx.api->query_events_drain(fx.ctx, fx.world, events, 16, &n) >= 0);
        } while (n == 16);
    }
    CHECK(done == queries);

    for (uint32_t q = 0; q < queries; ++q) {
        Outcome& o = (*out)[q];
        ages_envq_query_info info;
        memset(&info, 0, sizeof info);
        info.size = sizeof info;
        info.version = AGES_ENVQ_QUERY_INFO_VERSION;
        CHECK(fx.api->query_info(fx.ctx, fx.world, handles[q], &info) == AGES_OK);
        o.status = info.status;

        uint32_t count = 0;
        o.items.assign(kMaxResults, ages_envq_result_item());
        o.results_rc = fx.api->query_results(fx.ctx, fx.world, handles[q], o.items.data(), kMaxResults, &count);
        o.items.resize(o.results_rc == AGES_OK && count <= kMaxResults ? count : 0);

        count = 0;
        o.debug.assign(kMaxResults, ages_envq_debug_item());
        o.values.assign(kMaxResults * 8, 0.0f);
        o.debug_rc = fx.api->query_debug_items(fx.ctx, fx.world, handles[q], o.debug.data(), kMaxResults,
                                               o.values.data(), o.values.size(), &count);
        const bool ok = o.debug_rc == AGES_OK && count <= kMaxResults;
        o.debug.resize(ok ? count : 0);
        o.values.resize(ok ? (size_t)count * t.desc.test_count * 2 : 0);
        CHECK(fx.api->query_release(fx.ctx, fx.world, handles[q]) == AGES_OK);
    }
    return true;
}

template <class T>
inline bool same_bytes(const std::vector<T>& a, const std::vector<T>& b)
{
    return a.size() == b.size() && (a.empty() || memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0);
}

} // namespace envqt
