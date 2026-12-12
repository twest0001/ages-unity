// Copyright (c) Tanner West. SPDX-License-Identifier: MIT

#include "templates.hpp"

#include <string.h>

#include "epic/query/types.hpp"
#include "epic/tags/tag_query.hpp"

namespace ages {
namespace envq {
namespace {

constexpr uint32_t kMaxItemsLimit = 1u << 20;
constexpr uint32_t kMaxBlob = 1u << 16;

ages_result bad(Host host, uint64_t id, const char* what, uint32_t index)
{
    host.logf(AGES_LOG_ERROR, "envq", "template %llu: %s (index %u)", static_cast<unsigned long long>(id), what, index);
    return AGES_ERR_INVALID_ARG;
}

bool in(int32_t v, int32_t lo, int32_t hi) { return v >= lo && v <= hi; }
bool finite(float f) { return __builtin_isfinite(f); }

bool trace_ok(const ages_envq_trace& t, int32_t max_shape)
{
    return in(t.mode, 0, AGES_ENVQ_TRACE_NAVIGATION_OVER_LEDGES) && in(t.shape, 0, max_shape) && finite(t.project_down)
           && finite(t.project_up) && finite(t.extent_x) && finite(t.extent_y) && finite(t.extent_z)
           && finite(t.post_projection_vertical_offset);
}

bool direction_ok(const ages_envq_direction& d) { return in(d.mode, 0, AGES_ENVQ_DIR_ROTATION); }

// Depth-first walk of a composite: appends the leaf generators in order. The
// depth bound rejects cycles; the count bound rejects exponential trees.
bool add_leaves(const ages_envq_generator_desc* gens, uint32_t count, uint32_t g, uint32_t depth, uint32_t first,
                Array<uint32_t>* leaves, uint32_t* error_at)
{
    *error_at = g;
    if (g >= count || depth > 8 || leaves->size() - first >= AGES_ENVQ_MAX_GENERATORS) return false;
    const ages_envq_generator_desc& d = gens[g];
    if (d.kind != AGES_ENVQ_GEN_COMPOSITE) return leaves->push(g);
    if (d.child_count == 0 || d.child_count > count || d.first_child > count - d.child_count) return false;
    for (uint32_t c = 0; c < d.child_count; ++c)
        if (!add_leaves(gens, count, d.first_child + c, depth + 1, first, leaves, error_at)) return false;
    return true;
}

int32_t native_item_type(const ages_envq_generator_desc& g)
{
    if (g.kind == AGES_ENVQ_GEN_ENTITIES || g.kind == AGES_ENVQ_GEN_PERCEIVED) return AGES_ENVQ_ITEM_ENTITY;
    if (g.kind == AGES_ENVQ_GEN_CONTEXT_ITEMS) return g.item_type;
    return AGES_ENVQ_ITEM_POINT;
}

uint64_t fnv(const void* data, uint64_t size, uint64_t h)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (uint64_t i = 0; i < size; ++i) h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
}

struct IdList {
    uint32_t ids[16] = {};
    uint32_t count = 0;
    void add(uint32_t id)
    {
        for (uint32_t i = 0; i < count && i < 16; ++i)
            if (ids[i] == id) return;
        if (count < 16) ids[count] = id;
        ++count;
    }
};

void note_value(const ages_envq_value& v, IdList* params)
{
    if (v.param) params->add(v.param);
}

void note_context(uint32_t c, IdList* contexts)
{
    if (c >= AGES_ENVQ_CTX_FIRST_HOST) contexts->add(c);
}

uint32_t request_bit(int32_t kind) { return 1u << kind; }

uint32_t trace_request(int32_t mode, bool projection)
{
    if (mode == AGES_ENVQ_TRACE_NAVIGATION)
        return request_bit(projection ? AGES_ENVQ_REQ_NAV_PROJECT : AGES_ENVQ_REQ_NAV_RAYCAST);
    if (mode == AGES_ENVQ_TRACE_NAVIGATION_OVER_LEDGES) return request_bit(AGES_ENVQ_REQ_NAV_LEDGES);
    if (mode == AGES_ENVQ_TRACE_NONE) return 0;
    return request_bit(AGES_ENVQ_REQ_TRACE_HIT);
}

}  // namespace

ages_result template_build(Host host, uint64_t id, const void* desc_ptr, Template** out)
{
    *out = nullptr;
    if (!desc_ptr || id == 0) return AGES_ERR_INVALID_ARG;
    const ages_envq_template_desc& d = *static_cast<const ages_envq_template_desc*>(desc_ptr);
    if (d.size < sizeof(d)) return AGES_ERR_INVALID_ARG;
    if (d.version != AGES_ENVQ_TEMPLATE_DESC_VERSION) return AGES_ERR_VERSION;
    if (!d.options || !d.generators || (!d.tests && d.test_count)) return bad(host, id, "null array", 0);
    if (d.option_count == 0 || d.option_count > AGES_ENVQ_MAX_OPTIONS) return bad(host, id, "option count", d.option_count);
    if (d.generator_count == 0 || d.generator_count > AGES_ENVQ_MAX_GENERATORS)
        return bad(host, id, "generator count", d.generator_count);
    if (d.test_count > AGES_ENVQ_MAX_TESTS) return bad(host, id, "test count", d.test_count);
    if (d.max_items > kMaxItemsLimit) return bad(host, id, "max_items", d.max_items);

    for (uint32_t i = 0; i < d.generator_count; ++i) {
        const ages_envq_generator_desc& g = d.generators[i];
        if (!in(g.kind, 0, AGES_ENVQ_GEN_KIND_COUNT - 1)) return bad(host, id, "generator kind", i);
        if (!in(g.item_type, 0, AGES_ENVQ_ITEM_ENTITY)) return bad(host, id, "generator item type", i);
        if (!in(g.normalization, 0, AGES_ENVQ_NORMALIZE_UNALTERED)) return bad(host, id, "normalization", i);
        if (!in(g.spacing, 0, AGES_ENVQ_SPACING_BY_NUMBER_OF_POINTS) || !direction_ok(g.arc))
            return bad(host, id, "spacing or arc", i);
        if (!trace_ok(g.projection, AGES_ENVQ_SHAPE_CAPSULE) || !trace_ok(g.trace, AGES_ENVQ_SHAPE_CAPSULE))
            return bad(host, id, "generator trace data", i);
        for (const ages_envq_value& v : g.v)
            if (!finite(v.value)) return bad(host, id, "generator value", i);
        if (g.kind == AGES_ENVQ_GEN_PERCEIVED && !in(g.category, -1, AGES_ENVQ_SENSE_COUNT - 1))
            return bad(host, id, "perceived sense", i);
        if (g.kind == AGES_ENVQ_GEN_PATHING_GRID && g.projection.mode != AGES_ENVQ_TRACE_NAVIGATION)
            return bad(host, id, "pathing grid needs a navigation projection", i);
    }

    for (uint32_t i = 0; i < d.test_count; ++i) {
        const ages_envq_test_desc& t = d.tests[i];
        if (!in(t.kind, 0, AGES_ENVQ_TEST_KIND_COUNT - 1)) return bad(host, id, "test kind", i);
        const int32_t max_mode = t.kind == AGES_ENVQ_TEST_DISTANCE ? AGES_ENVQ_DISTANCE_ABS_Z
                                 : t.kind == AGES_ENVQ_TEST_DOT    ? AGES_ENVQ_DOT_2D
                                 : (t.kind == AGES_ENVQ_TEST_PATHFINDING || t.kind == AGES_ENVQ_TEST_PATHFINDING_BATCH)
                                     ? AGES_ENVQ_PATH_LENGTH
                                     : 0;
        if (!in(t.mode, 0, max_mode)) return bad(host, id, "test mode", i);
        if (!in(t.purpose, 0, 2) || !in(t.filter_type, 0, 3) || !in(t.cost, -1, 2) || !in(t.score_equation, 0, 4)
            || !in(t.clamp_min_type, 0, 2) || !in(t.clamp_max_type, 0, 2) || !in(t.normalization_type, 0, 1)
            || !in(t.context_filter_op, 0, 1) || !in(t.context_score_op, 0, 3))
            return bad(host, id, "test enum", i);
        const ages_envq_value* values[] = { &t.bool_value, &t.float_min, &t.float_max, &t.clamp_min, &t.clamp_max,
                                            &t.scoring_factor, &t.reference, &t.v[0], &t.v[1], &t.v[2], &t.v[3] };
        for (const ages_envq_value* v : values)
            if (!finite(v->value)) return bad(host, id, "test value", i);
        if (!direction_ok(t.line_a) || !direction_ok(t.line_b)) return bad(host, id, "test direction", i);
        const int32_t max_shape = t.kind == AGES_ENVQ_TEST_OVERLAP ? AGES_ENVQ_OVERLAP_CAPSULE : AGES_ENVQ_SHAPE_CAPSULE;
        if (!trace_ok(t.trace, max_shape) || !finite(t.overlap_offset.x) || !finite(t.overlap_offset.y)
            || !finite(t.overlap_offset.z))
            return bad(host, id, "test trace data", i);
        if (t.kind == AGES_ENVQ_TEST_TAGS) {
            if (!t.tag_query || t.tag_query_size == 0 || t.tag_query_size > kMaxBlob) return bad(host, id, "tag query", i);
            const tags::TagSet empty = { nullptr, 0, nullptr, 0 };
            bool match = false;
            if (tags::evaluate_query(t.tag_query, t.tag_query_size, empty,
                                     [](uint32_t a, uint32_t b) { return a == b; }, &match)
                != AGES_OK)
                return bad(host, id, "tag query blob does not parse", i);
        }
    }

    Template* t = host.create<Template>(host);
    if (!t) return AGES_ERR_OUT_OF_MEMORY;
    t->id = id;
    if (d.max_items) t->max_items = d.max_items;
    ages_result result = AGES_OK;
    bool ok = t->gens.append(d.generators, d.generator_count) && t->tests.append(d.tests, d.test_count)
              && t->blob_offset.resize(d.test_count);
    // The caller's padding must not reach the hash.
    for (uint32_t i = 0; ok && i < t->gens.size(); ++i) t->gens[i]._pad0 = 0;
    for (uint32_t i = 0; ok && i < t->tests.size(); ++i) t->tests[i]._pad0 = 0;
    for (uint32_t i = 0; ok && i < d.test_count; ++i) {
        ages_envq_test_desc& test = t->tests[i];
        t->blob_offset[i] = t->blobs.size();
        if (test.kind == AGES_ENVQ_TEST_TAGS)
            ok = t->blobs.append(static_cast<const uint8_t*>(test.tag_query), uint32_t(test.tag_query_size));
        else
            test.tag_query_size = 0;
        test.tag_query = nullptr;
        // 5.9 SetWorkOnFloatValues(false): bool tests filter by match and score constant.
        if (ok && !test_works_on_floats(test)) {
            test.filter_type = AGES_ENVQ_FILTER_MATCH;
            test.score_equation = AGES_ENVQ_SCORE_CONSTANT;
        }
        if (test.cost == AGES_ENVQ_COST_DEFAULT) test.cost = test_default_cost(test.kind);
    }

    IdList contexts, params;
    uint32_t kinds = 0, flags = 0;
    for (uint32_t o = 0; ok && result == AGES_OK && o < d.option_count; ++o) {
        const ages_envq_option_desc& od = d.options[o];
        if (od.generator >= d.generator_count) {
            result = bad(host, id, "option generator", o);
            break;
        }
        if (od.test_count > d.test_count || od.first_test > d.test_count - od.test_count) {
            result = bad(host, id, "option test range", o);
            break;
        }
        OptionPlan plan = {};
        plan.root = od.generator;
        plan.leaf_first = t->leaves.size();
        plan.order_first = t->order_all.size();
        plan.test_count = od.test_count;
        uint32_t error_at = 0;
        if (!add_leaves(t->gens.data(), d.generator_count, od.generator, 0, plan.leaf_first, &t->leaves, &error_at)) {
            result = bad(host, id, "composite children (cycle, range or count)", error_at);
            break;
        }
        plan.leaf_count = t->leaves.size() - plan.leaf_first;
        const ages_envq_generator_desc& root = t->gens[od.generator];
        if (root.kind == AGES_ENVQ_GEN_COMPOSITE && !(root.flags & AGES_ENVQ_GEN_ALLOW_MIXED_TYPES)) {
            for (uint32_t l = 1; l < plan.leaf_count; ++l)
                if (native_item_type(t->gens[t->leaves[plan.leaf_first + l]])
                    != native_item_type(t->gens[t->leaves[plan.leaf_first]])) {
                    result = bad(host, id, "composite children produce different item types", od.generator);
                    break;
                }
        }
        if (result != AGES_OK) break;
        ok = t->order_all.resize(plan.order_first + od.test_count)
             && t->order_single.resize(plan.order_first + od.test_count);
        if (!ok) break;
        const bool auto_sort = (root.flags & AGES_ENVQ_GEN_AUTO_SORT_TESTS) != 0;
        sort_tests(t->tests.data(), od.first_test, od.test_count, auto_sort, false, t->order_all.data() + plan.order_first);
        sort_tests(t->tests.data(), od.first_test, od.test_count, auto_sort, true, t->order_single.data() + plan.order_first);
        ok = t->options.push(plan);
        for (uint32_t l = 0; l < plan.leaf_count; ++l) {
            const ages_envq_generator_desc& g = t->gens[t->leaves[plan.leaf_first + l]];
            note_context(g.center, &contexts);
            note_context(g.arc.from, &contexts);
            note_context(g.arc.to, &contexts);
            note_context(g.arc.rotation, &contexts);
            for (const ages_envq_value& v : g.v) note_value(v, &params);
            if (g.kind == AGES_ENVQ_GEN_PERCEIVED) flags |= AGES_ENVQ_TPL_USES_PERCEPTION;
            if (g.kind != AGES_ENVQ_GEN_ENTITIES && g.kind != AGES_ENVQ_GEN_PERCEIVED)
                kinds |= trace_request(g.projection.mode, true);
            if (g.kind == AGES_ENVQ_GEN_ON_CIRCLE) kinds |= trace_request(g.trace.mode, false);
            if (g.kind == AGES_ENVQ_GEN_PATHING_GRID) kinds |= request_bit(AGES_ENVQ_REQ_PATH);
        }
    }
    for (uint32_t i = 0; ok && result == AGES_OK && i < t->tests.size(); ++i) {
        const ages_envq_test_desc& test = t->tests[i];
        note_context(test.context, &contexts);
        note_context(test.line_a.from, &contexts);
        note_context(test.line_a.to, &contexts);
        note_context(test.line_a.rotation, &contexts);
        note_context(test.line_b.from, &contexts);
        note_context(test.line_b.to, &contexts);
        note_context(test.line_b.rotation, &contexts);
        const ages_envq_value* values[] = { &test.bool_value, &test.float_min, &test.float_max, &test.clamp_min,
                                            &test.clamp_max, &test.scoring_factor, &test.reference,
                                            &test.v[0], &test.v[1], &test.v[2], &test.v[3] };
        for (const ages_envq_value* v : values) note_value(*v, &params);
        switch (test.kind) {
        case AGES_ENVQ_TEST_TRACE: kinds |= request_bit(AGES_ENVQ_REQ_TRACE_TEST); break;
        case AGES_ENVQ_TEST_OVERLAP: kinds |= request_bit(AGES_ENVQ_REQ_OVERLAP); break;
        case AGES_ENVQ_TEST_PROJECT: kinds |= trace_request(test.trace.mode, true); break;
        case AGES_ENVQ_TEST_PATHFINDING:
        case AGES_ENVQ_TEST_PATHFINDING_BATCH: kinds |= request_bit(AGES_ENVQ_REQ_PATH); break;
        case AGES_ENVQ_TEST_VOLUME: kinds |= request_bit(AGES_ENVQ_REQ_VOLUME); break;
        case AGES_ENVQ_TEST_HOST: kinds |= request_bit(AGES_ENVQ_REQ_HOST_TEST); break;
        default: break;
        }
    }
    if (!ok) result = AGES_ERR_OUT_OF_MEMORY;
    if (result != AGES_OK) {
        host.destroy(t);
        return result;
    }

    t->info.size = sizeof(t->info);
    t->info.version = AGES_ENVQ_TEMPLATE_INFO_VERSION;
    t->info.option_count = d.option_count;
    t->info.generator_count = d.generator_count;
    t->info.test_count = d.test_count;
    t->info.max_items = t->max_items;
    t->info.request_kinds = kinds;
    t->info.flags = flags;
    t->info.context_count = contexts.count;
    memcpy(t->info.contexts, contexts.ids, sizeof(contexts.ids));
    t->info.param_count = params.count;
    memcpy(t->info.params, params.ids, sizeof(params.ids));

    // Same template? (state_load). The structs have no implicit padding.
    uint64_t h = 0xCBF29CE484222325ull;
    h = fnv(&t->max_items, sizeof(t->max_items), h);
    for (uint32_t o = 0; o < d.option_count; ++o) h = fnv(&d.options[o], 3 * sizeof(uint32_t), h);
    h = fnv(t->gens.data(), uint64_t(t->gens.size()) * sizeof(ages_envq_generator_desc), h);
    h = fnv(t->tests.data(), uint64_t(t->tests.size()) * sizeof(ages_envq_test_desc), h);
    t->hash = fnv(t->blobs.data(), t->blobs.size(), h);
    *out = t;
    return AGES_OK;
}

}  // namespace envq
}  // namespace ages
