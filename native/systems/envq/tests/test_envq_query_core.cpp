// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Tests for the query half of envq, through its function table only. Expected
// values are worked out by hand from the 5.9 rules named at each case.

#include <math.h>

#include "../../sobj/tests/test_host.hpp"  // leak-counting host, Z up, X forward, -Y right
#include "ages/ages_envq.h"
#include "epic/include/ages/epic/ages_envq_defs.h"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace {

const ages_plugin_desc* g_desc;
const ages_envq_api* g_api;

constexpr uint32_t kHostContext = 100;
constexpr uint64_t kTemplate = 7;

bool near_to(float a, float b) { return fabsf(a - b) < 1e-5f; }

ages_envq_generator_desc generator(int32_t kind)
{
    ages_envq_generator_desc g = {};
    g.kind = kind;
    g.flags = AGES_ENVQ_GEN_AUTO_SORT_TESTS;
    g.center = AGES_ENVQ_CTX_QUERIER;
    return g;
}

ages_envq_generator_desc grid(float half, float space)
{
    ages_envq_generator_desc g = generator(AGES_ENVQ_GEN_SIMPLE_GRID);
    g.v[0].value = half;
    g.v[1].value = space;
    return g;
}

ages_envq_test_desc test_of(int32_t kind, int32_t purpose, int32_t filter)
{
    ages_envq_test_desc t = {};
    t.kind = kind;
    t.purpose = purpose;
    t.filter_type = filter;
    t.cost = AGES_ENVQ_COST_DEFAULT;
    t.context = AGES_ENVQ_CTX_QUERIER;
    t.bool_value.value = 1.0f;
    t.scoring_factor.value = 1.0f;
    return t;
}

ages_envq_test_desc distance_score(float factor)
{
    ages_envq_test_desc t = test_of(AGES_ENVQ_TEST_DISTANCE, AGES_ENVQ_PURPOSE_SCORE, AGES_ENVQ_FILTER_RANGE);
    t.scoring_factor.value = factor;
    return t;
}

ages_envq_test_desc distance_max(float max)
{
    ages_envq_test_desc t = test_of(AGES_ENVQ_TEST_DISTANCE, AGES_ENVQ_PURPOSE_FILTER, AGES_ENVQ_FILTER_MAXIMUM);
    t.float_max.value = max;
    return t;
}

// Passes when the trace to the querier does not hit the wall.
ages_envq_test_desc clear_trace()
{
    ages_envq_test_desc t = test_of(AGES_ENVQ_TEST_TRACE, AGES_ENVQ_PURPOSE_FILTER, AGES_ENVQ_FILTER_MATCH);
    t.bool_value.value = 0.0f;
    return t;
}

ages_result register_template(ages_plugin_ctx* ctx, const std::vector<ages_envq_option_desc>& options,
                              const std::vector<ages_envq_generator_desc>& gens,
                              const std::vector<ages_envq_test_desc>& tests, uint64_t id = kTemplate)
{
    ages_envq_template_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_ENVQ_TEMPLATE_DESC_VERSION;
    d.option_count = uint32_t(options.size());
    d.generator_count = uint32_t(gens.size());
    d.test_count = uint32_t(tests.size());
    d.options = options.data();
    d.generators = gens.data();
    d.tests = tests.data();
    return g_api->template_register(ctx, id, &d);
}

ages_result register_one(ages_plugin_ctx* ctx, const ages_envq_generator_desc& g,
                         const std::vector<ages_envq_test_desc>& tests)
{
    return register_template(ctx, { { 0, 0, uint32_t(tests.size()), 0 } }, { g }, tests);
}

struct Ctx {
    ages_plugin_ctx* ctx = nullptr;
    Ctx() { CHECK(g_desc->init(test::host(), &ctx) == AGES_OK); }
    ~Ctx() { g_desc->shutdown(ctx); }
};

ages_envq_world make_world(ages_plugin_ctx* ctx)
{
    ages_envq_world_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_ENVQ_WORLD_DESC_VERSION;
    d.cell_size = 4.0f;
    d.seed = 5;
    ages_envq_world w = {};
    CHECK(g_api->world_create(ctx, &d, &w) == AGES_OK);
    return w;
}

ages_envq_query run(ages_plugin_ctx* ctx, ages_envq_world w, int32_t mode, uint32_t flags = 0,
                    const std::vector<ages_envq_context_value>& contexts = {})
{
    ages_envq_run_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_ENVQ_RUN_DESC_VERSION;
    d.template_id = kTemplate;
    d.mode = mode;
    d.flags = flags;
    d.querier_rot.w = 1.0f;
    d.context_count = uint32_t(contexts.size());
    d.contexts = contexts.data();
    ages_envq_query q = {};
    CHECK(g_api->query_run(ctx, w, &d, &q) == AGES_OK);
    return q;
}

ages_envq_context_value at(float x, float y = 0.0f)
{
    ages_envq_context_value v = {};
    v.context = kHostContext;
    v.pos = { x, y, 0.0f };
    v.rot.w = 1.0f;
    return v;
}

// The toy world: a wall in the plane x = -0.5.
ages_envq_host_result answer(const ages_envq_host_request& r)
{
    ages_envq_host_result out = {};
    if (r.kind == AGES_ENVQ_REQ_TRACE_TEST) out.hit = (r.a.x < -0.5f) != (r.b.x < -0.5f);
    return out;
}

struct Drive {
    uint32_t capacity = 256;
    uint32_t budget = 0;
    uint32_t rounds = 64;  // per frame; the last block written is then dropped
};

// One frame. Returns the number of requests answered.
uint32_t frame(ages_plugin_ctx* ctx, ages_envq_world w, const Drive& d)
{
    uint32_t slots = 0, answered = 0, finished = 0;
    // A damaged blob may load with another world handle: not a failure here.
    if (g_api->query_frame_begin(ctx, w, &slots) != AGES_OK) return 0;
    std::vector<ages_envq_host_request> requests(size_t(slots) * d.capacity);
    std::vector<ages_envq_host_result> results(requests.size());
    std::vector<uint32_t> counts(slots);
    for (uint32_t round = 0; slots && round < d.rounds; ++round) {
        ages_envq_step_packet p = {};
        p.size = sizeof(p);
        p.version = AGES_ENVQ_STEP_PACKET_VERSION;
        p.world = w;
        p.round = round;
        p.request_capacity = d.capacity;
        p.item_budget = d.budget;
        p.requests = { requests.data(), requests.size(), sizeof(ages_envq_host_request), 0 };
        p.request_counts = { counts.data(), counts.size(), sizeof(uint32_t), 0 };
        if (round) p.results = { results.data(), results.size(), sizeof(ages_envq_host_result), 0 };
        CHECK(g_api->query_step_range(ctx, &p, 0, slots) == AGES_OK);
        bool any = false;
        for (uint32_t s = 0; s < slots; ++s)
            for (uint32_t i = 0; i < counts[s]; ++i) {
                results[size_t(s) * d.capacity + i] = answer(requests[size_t(s) * d.capacity + i]);
                any = true;
                if (round + 1 < d.rounds) ++answered;
            }
        if (!any) break;
    }
    CHECK(g_api->query_frame_end(ctx, w, &finished) == AGES_OK);
    return answered;
}

ages_envq_query_info info_of(ages_plugin_ctx* ctx, ages_envq_world w, ages_envq_query q)
{
    ages_envq_query_info i = {};
    i.size = sizeof(i);
    i.version = AGES_ENVQ_QUERY_INFO_VERSION;
    CHECK(g_api->query_info(ctx, w, q, &i) == AGES_OK);
    return i;
}

std::vector<ages_envq_result_item> finish(ages_plugin_ctx* ctx, ages_envq_world w, ages_envq_query q,
                                          const Drive& d = Drive())
{
    for (int i = 0; i < 20000 && info_of(ctx, w, q).status == AGES_ENVQ_STATUS_PROCESSING; ++i) frame(ctx, w, d);
    CHECK(info_of(ctx, w, q).status != AGES_ENVQ_STATUS_PROCESSING);
    std::vector<ages_envq_result_item> out(256);
    uint32_t n = 0;
    CHECK(g_api->query_results(ctx, w, q, out.data(), uint32_t(out.size()), &n) == AGES_OK);
    out.resize(n);
    return out;
}

bool same(const std::vector<ages_envq_result_item>& a, const std::vector<ages_envq_result_item>& b)
{
    return a.size() == b.size() && (a.empty() || !memcmp(a.data(), b.data(), a.size() * sizeof(a[0])));
}

// 3 x 3 grid of side 1 around the origin: item index x * 3 + y sits at
// (1 - x, y - 1) here (items are center - forward * dx - right * dy).
void grid_and_distance()
{
    Ctx c;
    const ages_envq_world w = make_world(c.ctx);
    CHECK(register_one(c.ctx, grid(1.0f, 1.0f), { distance_score(1.0f) }) == AGES_OK);
    auto r = finish(c.ctx, w, run(c.ctx, w, AGES_ENVQ_RUN_ALL_MATCHING));
    CHECK(r.size() == 9);
    if (r.size() == 9) {
        // Linear, absolute base: score = d / sqrt(2). Equal scores: later item first.
        CHECK(near_to(r[0].score, 1.0f) && near_to(r[0].pos.x, -1.0f) && near_to(r[0].pos.y, 1.0f));
        CHECK(near_to(r[4].score, sqrtf(0.5f)));
        CHECK(near_to(r[8].score, 0.0f) && near_to(r[8].pos.x, 0.0f) && near_to(r[8].pos.y, 0.0f));
    }
    // A negative factor prefers the near item.
    CHECK(register_one(c.ctx, grid(1.0f, 1.0f), { distance_score(-1.0f) }) == AGES_OK);
    r = finish(c.ctx, w, run(c.ctx, w, AGES_ENVQ_RUN_SINGLE_BEST));
    CHECK(r.size() == 1 && near_to(r[0].pos.x, 0.0f) && near_to(r[0].pos.y, 0.0f));
    CHECK(register_one(c.ctx, grid(1.0f, 1.0f), { distance_max(1.1f) }) == AGES_OK);
    r = finish(c.ctx, w, run(c.ctx, w, AGES_ENVQ_RUN_ALL_MATCHING));
    CHECK(r.size() == 5);
    CHECK(register_one(c.ctx, grid(1.0f, 0.0f), {}) == AGES_OK);  // zero spacing: no items
    const ages_envq_query q = run(c.ctx, w, AGES_ENVQ_RUN_ALL_MATCHING);
    CHECK(finish(c.ctx, w, q).empty() && info_of(c.ctx, w, q).status == AGES_ENVQ_STATUS_FAILED);
}

// NormalizeItemScores: items at distance 1, 2 and 4.
void normalization()
{
    Ctx c;
    const ages_envq_world w = make_world(c.ctx);
    ages_envq_generator_desc g = generator(AGES_ENVQ_GEN_CONTEXT_ITEMS);
    g.center = kHostContext;
    g.normalization = AGES_ENVQ_NORMALIZE_UNALTERED;
    const std::vector<ages_envq_context_value> items = { at(1), at(2), at(4) };
    auto check = [&](const ages_envq_test_desc& t, float a, float b, float d) {
        CHECK(register_one(c.ctx, g, { t }) == AGES_OK);
        const auto r = finish(c.ctx, w, run(c.ctx, w, AGES_ENVQ_RUN_ALL_MATCHING, 0, items));
        CHECK(r.size() == 3);
        for (const auto& item : r)
            CHECK(near_to(item.score, item.pos.x == 1.0f ? a : item.pos.x == 2.0f ? b : d));
    };
    ages_envq_test_desc t = distance_score(1.0f);
    check(t, 0.25f, 0.5f, 1.0f);
    t.normalization_type = AGES_ENVQ_NORMALIZATION_RELATIVE;
    check(t, 0.0f, 1.0f / 3.0f, 1.0f);
    t = distance_score(1.0f);
    t.score_equation = AGES_ENVQ_SCORE_SQUARE;
    check(t, 0.0625f, 0.25f, 1.0f);
    t.score_equation = AGES_ENVQ_SCORE_SQUARE_ROOT;
    check(t, 0.5f, sqrtf(0.5f), 1.0f);
    t.score_equation = AGES_ENVQ_SCORE_INVERSE_LINEAR;
    check(t, 0.75f, 0.5f, 0.0f);
    t.score_equation = AGES_ENVQ_SCORE_CONSTANT;
    check(t, 1.0f, 1.0f, 1.0f);
    t = distance_score(1.0f);
    t.clamp_max_type = AGES_ENVQ_CLAMP_SPECIFIED;
    t.clamp_max.value = 2.0f;
    check(t, 0.5f, 1.0f, 1.0f);
    t = distance_score(1.0f);
    t.flags = AGES_ENVQ_TEST_DEFINE_REFERENCE;
    t.reference.value = 2.0f;
    check(t, 0.5f, 1.0f, 0.0f);
    check(distance_score(-2.0f), 1.5f, 1.0f, 0.0f);
}

void context_ops_and_options()
{
    Ctx c;
    const ages_envq_world w = make_world(c.ctx);
    const ages_envq_generator_desc here = generator(AGES_ENVQ_GEN_CURRENT_LOCATION);
    const std::vector<ages_envq_context_value> two = { at(1), at(5) };
    ages_envq_test_desc t = distance_max(2.0f);
    t.context = kHostContext;
    CHECK(register_one(c.ctx, here, { t }) == AGES_OK);
    CHECK(finish(c.ctx, w, run(c.ctx, w, AGES_ENVQ_RUN_ALL_MATCHING, 0, two)).empty());  // all pass
    t.context_filter_op = AGES_ENVQ_CONTEXT_FILTER_ANY_PASS;
    CHECK(register_one(c.ctx, here, { t }) == AGES_OK);
    CHECK(finish(c.ctx, w, run(c.ctx, w, AGES_ENVQ_RUN_ALL_MATCHING, 0, two)).size() == 1);
    // Nothing passes the first option: fall through to the second.
    ages_envq_test_desc farther = distance_max(0.0f);
    farther.filter_type = AGES_ENVQ_FILTER_MINIMUM;
    farther.float_min.value = 100.0f;
    CHECK(register_template(c.ctx, { { 0, 0, 1, 0 }, { 1, 1, 0, 0 } }, { grid(1, 1), here }, { farther }) == AGES_OK);
    const ages_envq_query q = run(c.ctx, w, AGES_ENVQ_RUN_SINGLE_BEST);
    CHECK(finish(c.ctx, w, q).size() == 1 && info_of(c.ctx, w, q).option_index == 1);
}

// Donut: arc 2 pi, 2 rings, 4 points; sections turn from forward toward right.
void donut()
{
    Ctx c;
    const ages_envq_world w = make_world(c.ctx);
    ages_envq_generator_desc g = generator(AGES_ENVQ_GEN_DONUT);
    g.spacing = AGES_ENVQ_SPACING_BY_NUMBER_OF_POINTS;
    g.v[0].value = 1.0f;
    g.v[1].value = 2.0f;
    g.v[2].value = 2.0f;
    g.v[3].value = 4.0f;
    g.v[5].value = 6.28318530718f;
    CHECK(register_one(c.ctx, g, {}) == AGES_OK);
    const auto r = finish(c.ctx, w, run(c.ctx, w, AGES_ENVQ_RUN_ALL_MATCHING));
    CHECK(r.size() == 8);
    if (r.size() == 8) {  // all score 0: results are in reverse generation order
        CHECK(near_to(r[7].pos.x, 1.0f) && near_to(r[7].pos.y, 0.0f));
        CHECK(near_to(r[6].pos.x, 2.0f));
        CHECK(near_to(r[5].pos.x, 0.0f) && near_to(r[5].pos.y, -1.0f));
    }
}

void sort_and_final_condition()
{
    Ctx c;
    const ages_envq_world w = make_world(c.ctx);
    CHECK(register_one(c.ctx, grid(1, 1), { distance_score(1.0f), clear_trace(), distance_max(10.0f) }) == AGES_OK);
    // All matching: filters first, cheaper first. Single best: the most
    // expensive filter runs last (CreateQueryInstance).
    const uint32_t all_order[3] = { 2, 1, 0 }, single_order[3] = { 2, 0, 1 };
    for (int pass = 0; pass < 2; ++pass) {
        const ages_envq_query q =
            run(c.ctx, w, pass ? AGES_ENVQ_RUN_SINGLE_BEST : AGES_ENVQ_RUN_ALL_MATCHING, AGES_ENVQ_RUN_DEBUG);
        const auto r = finish(c.ctx, w, q);
        uint32_t order[3] = {}, n = 0;
        CHECK(g_api->query_debug_tests(c.ctx, w, q, order, 3, &n) == AGES_OK && n == 3);
        CHECK(!memcmp(order, pass ? single_order : all_order, sizeof(order)));
        if (!pass) {
            CHECK(r.size() == 6);  // the three items at x = -1 are behind the wall
            continue;
        }
        // Best score first: items 8 and 6 are blocked, item 2 at (1, 1) passes.
        CHECK(r.size() == 1 && near_to(r[0].pos.x, 1.0f) && near_to(r[0].pos.y, 1.0f) && near_to(r[0].score, 1.0f));
        ages_envq_debug_item items[9];
        float values[9 * 3 * 2];
        CHECK(g_api->query_debug_items(c.ctx, w, q, items, 9, values, 54, &n) == AGES_OK && n == 9);
        CHECK(!items[8].valid && items[8].failed_test == 2 && items[2].valid);
    }
    // Capacity 1 asks only until the first pass.
    Drive one;
    one.capacity = 1;
    const ages_envq_query q = run(c.ctx, w, AGES_ENVQ_RUN_SINGLE_BEST);
    CHECK(finish(c.ctx, w, q, one).size() == 1 && info_of(c.ctx, w, q).host_requests == 3);
}

// DESIGN section 5.3: results do not depend on capacity, budget or drops.
void protocol()
{
    Ctx c;
    const ages_envq_world w = make_world(c.ctx);
    CHECK(register_one(c.ctx, grid(3, 1), { clear_trace(), distance_score(1.0f) }) == AGES_OK);
    const int32_t modes[] = { AGES_ENVQ_RUN_ALL_MATCHING, AGES_ENVQ_RUN_SINGLE_BEST };
    for (int32_t mode : modes) {
        const auto base = finish(c.ctx, w, run(c.ctx, w, mode));
        CHECK(!base.empty());
        Drive capacity, budget, drops;
        capacity.capacity = 1;
        budget.budget = 1;
        drops.rounds = 2;
        drops.capacity = 5;
        for (const Drive& d : { capacity, budget, drops })
            CHECK(same(base, finish(c.ctx, w, run(c.ctx, w, mode), d)));
    }
}

void hot_swap()
{
    Ctx a;
    const ages_envq_world w = make_world(a.ctx);
    CHECK(register_one(a.ctx, grid(3, 1), { clear_trace(), distance_score(1.0f) }) == AGES_OK);
    const auto base = finish(a.ctx, w, run(a.ctx, w, AGES_ENVQ_RUN_ALL_MATCHING));
    const ages_envq_query q = run(a.ctx, w, AGES_ENVQ_RUN_ALL_MATCHING, AGES_ENVQ_RUN_DEBUG);
    Drive slow;
    slow.capacity = 3;
    slow.rounds = 3;
    frame(a.ctx, w, slow);
    CHECK(info_of(a.ctx, w, q).status == AGES_ENVQ_STATUS_PROCESSING);
    const test::Bytes blob = test::save_state(g_desc, a.ctx);
    Ctx b;
    CHECK(register_one(b.ctx, grid(3, 1), { clear_trace(), distance_score(1.0f) }) == AGES_OK);
    CHECK(g_desc->state_load(b.ctx, blob.data(), blob.size()) == AGES_OK);
    CHECK(same(base, finish(b.ctx, w, q, slow)));
    // A template that changed aborts the running query.
    Ctx d;
    CHECK(register_one(d.ctx, grid(2, 1), {}) == AGES_OK);
    CHECK(g_desc->state_load(d.ctx, blob.data(), blob.size()) == AGES_OK);
    CHECK(info_of(d.ctx, w, q).status == AGES_ENVQ_STATUS_ABORTED);
    // Damaged blobs fail or load; they never crash.
    test::Random rng(11);
    test::g_quiet = true;
    for (int i = 0; i < 2000; ++i) {
        test::Bytes bad = test::mutate(blob, rng);
        test::reseal(bad);
        Ctx e;
        register_one(e.ctx, grid(3, 1), { clear_trace(), distance_score(1.0f) });
        if (g_desc->state_load(e.ctx, bad.data(), bad.size()) == AGES_OK) frame(e.ctx, w, slow);
    }
    test::g_quiet = false;
}

// A parameter the run does not supply reads as 0 and is reported.
void missing_param()
{
    Ctx c;
    const ages_envq_world w = make_world(c.ctx);
    ages_envq_generator_desc g = grid(1, 1);
    g.v[0].param = ages_name_id("HalfSize");
    CHECK(register_one(c.ctx, g, {}) == AGES_OK);
    const ages_envq_query q = run(c.ctx, w, AGES_ENVQ_RUN_ALL_MATCHING);
    CHECK(finish(c.ctx, w, q).empty());
    CHECK(info_of(c.ctx, w, q).flags & AGES_ENVQ_QINFO_MISSING_PARAM);
}

void robustness()
{
    Ctx c;
    const ages_envq_world w = make_world(c.ctx);
    test::g_quiet = true;
    ages_envq_generator_desc self = generator(AGES_ENVQ_GEN_COMPOSITE);
    self.first_child = 0;
    self.child_count = 1;
    CHECK(register_one(c.ctx, self, {}) == AGES_ERR_INVALID_ARG);
    CHECK(register_one(c.ctx, generator(99), {}) == AGES_ERR_INVALID_ARG);
    CHECK(g_api->template_register(c.ctx, 1, nullptr) == AGES_ERR_INVALID_ARG);
    ages_envq_run_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_ENVQ_RUN_DESC_VERSION;
    d.template_id = 12345;
    d.querier_rot.w = 1.0f;
    ages_envq_query q = {};
    CHECK(g_api->query_run(c.ctx, w, &d, &q) == AGES_ERR_NOT_FOUND);
    CHECK(g_api->query_abort(c.ctx, w, q) == AGES_ERR_INVALID_HANDLE);
    CHECK(g_api->query_release(c.ctx, { 0 }, q) == AGES_ERR_INVALID_HANDLE);
    CHECK(g_api->query_step_range(c.ctx, nullptr, 0, 1) == AGES_ERR_INVALID_ARG);
    test::g_quiet = false;
}

// Items on the context values, scores left unaltered, so each expected score is
// the weighted value NormalizeItemScores gives.
ages_envq_generator_desc context_items()
{
    ages_envq_generator_desc g = generator(AGES_ENVQ_GEN_CONTEXT_ITEMS);
    g.center = kHostContext;
    g.normalization = AGES_ENVQ_NORMALIZE_UNALTERED;
    return g;
}

// Distances 1, 2 and 4 from the querier.
void filters_and_clamps()
{
    Ctx c;
    const ages_envq_world w = make_world(c.ctx);
    const std::vector<ages_envq_context_value> items = { at(1), at(2), at(4) };
    auto kept = [&](const ages_envq_test_desc& t) {
        CHECK(register_one(c.ctx, context_items(), { t }) == AGES_OK);
        return finish(c.ctx, w, run(c.ctx, w, AGES_ENVQ_RUN_ALL_MATCHING, 0, items));
    };
    ages_envq_test_desc t = test_of(AGES_ENVQ_TEST_DISTANCE, AGES_ENVQ_PURPOSE_FILTER, AGES_ENVQ_FILTER_MINIMUM);
    t.float_min.value = 2.0f;
    CHECK(kept(t).size() == 2);
    t.filter_type = AGES_ENVQ_FILTER_MAXIMUM;
    t.float_max.value = 2.0f;
    CHECK(kept(t).size() == 2);
    t.filter_type = AGES_ENVQ_FILTER_RANGE;
    t.float_min.value = 1.5f;
    t.float_max.value = 3.0f;
    auto r = kept(t);
    CHECK(r.size() == 1 && near_to(r[0].pos.x, 2.0f));
    // Both clamps at the filter thresholds 2 and 4: 2 scores 0, 4 scores 1.
    t.purpose = AGES_ENVQ_PURPOSE_FILTER_AND_SCORE;
    t.float_min.value = 2.0f;
    t.float_max.value = 4.0f;
    t.clamp_min_type = AGES_ENVQ_CLAMP_FILTER_THRESHOLD;
    t.clamp_max_type = AGES_ENVQ_CLAMP_FILTER_THRESHOLD;
    r = kept(t);
    CHECK(r.size() == 2 && near_to(r[0].score, 1.0f) && near_to(r[1].score, 0.0f));
    // A specified lower clamp of 2: the item at 1 is raised to it.
    t = distance_score(1.0f);
    t.clamp_min_type = AGES_ENVQ_CLAMP_SPECIFIED;
    t.clamp_min.value = 2.0f;
    r = kept(t);
    CHECK(r.size() == 3 && near_to(r[0].score, 1.0f) && near_to(r[1].score, 0.0f) && near_to(r[2].score, 0.0f));
}

// Items at 0 and 10, each measured to 1 and 3: distances {1, 3} and {9, 7}.
void context_score_ops()
{
    Ctx c;
    const ages_envq_world w = make_world(c.ctx);
    std::vector<ages_envq_context_value> values = { at(0), at(10), at(1), at(3) };
    values[2].context = kHostContext + 1;
    values[3].context = kHostContext + 1;
    ages_envq_test_desc t = distance_score(1.0f);
    t.context = kHostContext + 1;
    const int32_t ops[] = { AGES_ENVQ_CONTEXT_SCORE_AVERAGE, AGES_ENVQ_CONTEXT_SCORE_MIN, AGES_ENVQ_CONTEXT_SCORE_MAX,
                            AGES_ENVQ_CONTEXT_SCORE_MULTIPLY };
    const float low[] = { 2.0f / 8.0f, 1.0f / 7.0f, 3.0f / 9.0f, 3.0f / 63.0f };
    for (int i = 0; i < 4; ++i) {
        t.context_score_op = ops[i];
        CHECK(register_one(c.ctx, context_items(), { t }) == AGES_OK);
        const auto r = finish(c.ctx, w, run(c.ctx, w, AGES_ENVQ_RUN_ALL_MATCHING, 0, values));
        CHECK(r.size() == 2 && near_to(r[0].score, 1.0f) && near_to(r[1].score, low[i]));
    }
}

void dot()
{
    Ctx c;
    const ages_envq_world w = make_world(c.ctx);
    ages_envq_test_desc t = test_of(AGES_ENVQ_TEST_DOT, AGES_ENVQ_PURPOSE_SCORE, AGES_ENVQ_FILTER_RANGE);
    t.mode = AGES_ENVQ_DOT_3D;
    t.line_a = { AGES_ENVQ_DIR_TWO_POINTS, AGES_ENVQ_CTX_QUERIER, AGES_ENVQ_CTX_ITEM, AGES_ENVQ_CTX_NONE };
    t.line_b = { AGES_ENVQ_DIR_ROTATION, AGES_ENVQ_CTX_NONE, AGES_ENVQ_CTX_NONE, AGES_ENVQ_CTX_QUERIER };
    CHECK(register_one(c.ctx, context_items(), { t }) == AGES_OK);
    // Ahead, to the side and behind: dot 1, 0, -1 over the span [-1, 1].
    const auto r = finish(c.ctx, w, run(c.ctx, w, AGES_ENVQ_RUN_ALL_MATCHING, 0, { at(-1), at(0, 1), at(1) }));
    CHECK(r.size() == 3 && near_to(r[0].score, 1.0f) && near_to(r[1].score, 0.5f) && near_to(r[2].score, 0.0f));
}

// Scores 1, 0.98, 0.8, 0.5: the 5% mode may pick the first two, 25% three.
void random_best()
{
    Ctx c;
    const ages_envq_world w = make_world(c.ctx);
    CHECK(register_one(c.ctx, context_items(), { distance_score(1.0f) }) == AGES_OK);
    const std::vector<ages_envq_context_value> items = { at(10), at(9.8f), at(8), at(5) };
    const int32_t modes[] = { AGES_ENVQ_RUN_RANDOM_BEST_5PCT, AGES_ENVQ_RUN_RANDOM_BEST_25PCT };
    const uint32_t expected[] = { 3u, 7u };  // bit i: item i was picked
    for (int m = 0; m < 2; ++m) {
        uint32_t seen = 0;
        for (int i = 0; i < 100; ++i) {
            const ages_envq_query q = run(c.ctx, w, modes[m], 0, items);
            const auto r = finish(c.ctx, w, q);
            CHECK(r.size() == 1);
            if (r.size() == 1)
                for (uint32_t k = 0; k < 4; ++k)
                    if (r[0].pos.x == items[k].pos.x) seen |= 1u << k;
            CHECK(g_api->query_release(c.ctx, w, q) == AGES_OK);
        }
        CHECK(seen == expected[m]);
    }
}

void composite_cone_truncation()
{
    Ctx c;
    const ages_envq_world w = make_world(c.ctx);
    ages_envq_generator_desc both = generator(AGES_ENVQ_GEN_COMPOSITE);
    both.first_child = 1;
    both.child_count = 2;
    const ages_envq_generator_desc here = generator(AGES_ENVQ_GEN_CURRENT_LOCATION);
    CHECK(register_template(c.ctx, { { 0, 0, 0, 0 } }, { both, here, grid(1, 1) }, {}) == AGES_OK);
    CHECK(finish(c.ctx, w, run(c.ctx, w, AGES_ENVQ_RUN_ALL_MATCHING)).size() == 10);
    // Points and entities mix only when the composite allows it.
    const ages_envq_generator_desc entities = generator(AGES_ENVQ_GEN_ENTITIES);
    test::g_quiet = true;
    CHECK(register_template(c.ctx, { { 0, 0, 0, 0 } }, { both, here, entities }, {}) == AGES_ERR_INVALID_ARG);
    test::g_quiet = false;
    both.flags |= AGES_ENVQ_GEN_ALLOW_MIXED_TYPES;
    CHECK(register_template(c.ctx, { { 0, 0, 0, 0 } }, { both, here, entities }, {}) == AGES_OK);

    // Cone of 90 degrees in steps of 45: angles -45 and 0, two points each,
    // plus the context location.
    ages_envq_generator_desc cone = generator(AGES_ENVQ_GEN_CONE);
    cone.flags |= AGES_ENVQ_GEN_INCLUDE_CONTEXT;
    cone.v[0].value = 1.0f;
    cone.v[1].value = 1.57079632679f;
    cone.v[2].value = 0.78539816340f;
    cone.v[3].value = 2.0f;
    CHECK(register_one(c.ctx, cone, {}) == AGES_OK);
    CHECK(finish(c.ctx, w, run(c.ctx, w, AGES_ENVQ_RUN_ALL_MATCHING)).size() == 5);

    // Four of the grid's nine items fit.
    const ages_envq_generator_desc g = grid(1, 1);
    const ages_envq_option_desc option = { 0, 0, 0, 0 };
    ages_envq_template_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_ENVQ_TEMPLATE_DESC_VERSION;
    d.max_items = 4;
    d.option_count = 1;
    d.generator_count = 1;
    d.options = &option;
    d.generators = &g;
    CHECK(g_api->template_register(c.ctx, kTemplate, &d) == AGES_OK);
    const ages_envq_query q = run(c.ctx, w, AGES_ENVQ_RUN_ALL_MATCHING);
    CHECK(finish(c.ctx, w, q).size() == 4);
    CHECK(info_of(c.ctx, w, q).flags & AGES_ENVQ_QINFO_TRUNCATED);
}

}  // namespace

int main()
{
    g_desc = ages_plugin_get(AGES_ABI_MAJOR);
    CHECK(g_desc != nullptr);
    if (!g_desc) return 1;
    g_api = static_cast<const ages_envq_api*>(g_desc->api);
    test::section("envq_query_grid_distance", grid_and_distance);
    test::section("envq_query_normalization", normalization);
    test::section("envq_query_context_ops_options", context_ops_and_options);
    test::section("envq_query_donut", donut);
    test::section("envq_query_sort_final_condition", sort_and_final_condition);
    test::section("envq_query_protocol", protocol);
    test::section("envq_query_hot_swap", hot_swap);
    test::section("envq_query_missing_param", missing_param);
    test::section("envq_query_robustness", robustness);
    test::section("envq_query_filters_clamps", filters_and_clamps);
    test::section("envq_query_context_score_ops", context_score_ops);
    test::section("envq_query_dot", dot);
    test::section("envq_query_random_best", random_best);
    test::section("envq_query_composite_cone_truncation", composite_cone_truncation);
    CHECK(test::g_live.load() == 0);
    if (test::g_live.load() != 0) printf("AGES-FAIL envq_query_leaks\n");
    return test::g_failures ? 1 : 0;
}
