// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AIModule/Private/EnvironmentQuery/Tests/EnvQueryTest_{Distance,Dot,Trace,Overlap,Project,Pathfinding,
//           Engine/Source/Runtime/AIModule/Private/EnvironmentQuery/Tests/  PathfindingBatch,Volume,GameplayTags}.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Changes: axes go through Space, and every world access is one host request per
// (item, context value). The host test kind is ours.

#include "epic/tags/tag_query.hpp"
#include "types.hpp"

namespace ages {
namespace envq {
namespace {

uint32_t line_count(const World& w, const QueryInstance& q, const ages_envq_direction& d)
{
    if (d.mode == AGES_ENVQ_DIR_ROTATION) return context_count(w, q, d.rotation);
    return context_count(w, q, d.from) * context_count(w, q, d.to);
}

ages_vec3 line_direction(const World& w, const QueryInstance& q, const ages_envq_direction& d, uint32_t k,
                         const Item& item)
{
    if (d.mode == AGES_ENVQ_DIR_ROTATION) return w.space.forward_of(context_value(w, q, d.rotation, k, &item).rot);
    const uint32_t tos = context_count(w, q, d.to);
    const ages_vec3 from = context_value(w, q, d.from, k / tos, &item).pos;
    const ages_vec3 to = context_value(w, q, d.to, k % tos, &item).pos;
    return dmath::normalize(dmath::sub(to, from));
}

void evaluate_distance(const World& w, QueryInstance& q, const ages_envq_test_desc& t, const Item& item)
{
    const float min = value_of(q, t.float_min);
    const float max = value_of(q, t.float_max);
    const uint32_t n = context_count(w, q, t.context);
    for (uint32_t k = 0; k < n; ++k) {
        const ages_vec3 delta = dmath::sub(context_value(w, q, t.context, k, &item).pos, item.pos);
        float d = 0.0f;
        switch (t.mode) {
        case AGES_ENVQ_DISTANCE_3D: d = dmath::length(delta); break;
        case AGES_ENVQ_DISTANCE_2D: d = dmath::length(w.space.horizontal(delta)); break;
        case AGES_ENVQ_DISTANCE_Z: d = w.space.vertical(delta); break;
        case AGES_ENVQ_DISTANCE_ABS_Z: d = __builtin_fabsf(w.space.vertical(delta)); break;
        default: break;
        }
        acc_set_float(q.s.acc, t, d, min, max);
    }
}

void evaluate_dot(const World& w, QueryInstance& q, const ages_envq_test_desc& t, const Item& item)
{
    const float min = value_of(q, t.float_min);
    const float max = value_of(q, t.float_max);
    const uint32_t na = line_count(w, q, t.line_a);
    const uint32_t nb = line_count(w, q, t.line_b);
    for (uint32_t i = 0; i < na; ++i) {
        const ages_vec3 a = line_direction(w, q, t.line_a, i, item);
        for (uint32_t j = 0; j < nb; ++j) {
            const ages_vec3 b = line_direction(w, q, t.line_b, j, item);
            float dot = t.mode == AGES_ENVQ_DOT_2D
                            ? dmath::dot(dmath::normalize(w.space.horizontal(a)), dmath::normalize(w.space.horizontal(b)))
                            : dmath::dot(a, b);
            if (__builtin_isnan(dot))
                dot = 0.0f;
            else if (t.flags & AGES_ENVQ_TEST_ABSOLUTE_VALUE)
                dot = __builtin_fabsf(dot);
            acc_set_float(q.s.acc, t, dot, min, max);
        }
    }
}

void evaluate_tags(const World& w, QueryInstance& q, const ages_envq_test_desc& t, const Item& item)
{
    const Entity* e = item.entity ? world_entity_find(w, item.entity) : nullptr;
    if (!e) {
        acc_force(q.s.acc, !(t.flags & AGES_ENVQ_TEST_REJECT_INCOMPATIBLE), kSkippedValue);
        return;
    }
    const uint32_t count = e->tags.count < AGES_TAG_SET_MAX ? e->tags.count : AGES_TAG_SET_MAX;
    const tags::TagSet set = { e->tags.ids, count, nullptr, 0 };
    const uint32_t index = uint32_t(&t - q.tpl->tests.data());
    bool match = false;
    // The blob was validated at template_register.
    tags::evaluate_query(q.tpl->tag_blob(index), t.tag_query_size, set,
                         [&](uint32_t tag, uint32_t query) { return w.tags.matches(tag, query); }, &match);
    acc_set_bool(q.s.acc, t, match, bool_of(q, t.bool_value));
}

}  // namespace

bool test_needs_host(const ages_envq_test_desc& t)
{
    switch (t.kind) {
    case AGES_ENVQ_TEST_DISTANCE:
    case AGES_ENVQ_TEST_DOT:
    case AGES_ENVQ_TEST_TAGS: return false;
    default: return true;
    }
}

bool test_has_inputs(const World& w, const QueryInstance& q, const ages_envq_test_desc& t)
{
    switch (t.kind) {
    case AGES_ENVQ_TEST_DISTANCE:
    case AGES_ENVQ_TEST_TRACE:
    case AGES_ENVQ_TEST_PATHFINDING:
    case AGES_ENVQ_TEST_PATHFINDING_BATCH: return context_count(w, q, t.context) > 0;
    case AGES_ENVQ_TEST_DOT: return line_count(w, q, t.line_a) > 0 && line_count(w, q, t.line_b) > 0;
    case AGES_ENVQ_TEST_PROJECT:
        return t.trace.mode == AGES_ENVQ_TRACE_NAVIGATION || t.trace.mode == AGES_ENVQ_TRACE_GEOMETRY_BY_CHANNEL
               || t.trace.mode == AGES_ENVQ_TRACE_GEOMETRY_BY_PROFILE;
    default: return true;
    }
}

void test_begin(const World& w, QueryInstance& q, const ages_envq_test_desc& t)
{
    q.s.test_param = 0.0f;
    if (t.kind != AGES_ENVQ_TEST_PATHFINDING_BATCH) return;
    // The batch test's scan range: the farthest item times the multiplier.
    const uint32_t n = context_count(w, q, t.context);
    float farthest = 0.0f;
    for (uint32_t k = 0; k < n; ++k) {
        const ages_vec3 from = context_value(w, q, t.context, k, nullptr).pos;
        for (uint32_t i = 0; i < q.items.size(); ++i) {
            if (q.items[i].discarded) continue;
            const float d = dmath::distance_sq(from, q.items[i].pos);
            if (d > farthest) farthest = d;
        }
    }
    const float limit = dmath::sqrt(farthest) * value_of(q, t.v[2]);
    q.s.test_param = limit > 0.0f ? limit : 0.0f;
}

void test_evaluate(const World& w, QueryInstance& q, const ages_envq_test_desc& t, uint32_t i)
{
    const Item item = q.items[i];
    switch (t.kind) {
    case AGES_ENVQ_TEST_DISTANCE: evaluate_distance(w, q, t, item); break;
    case AGES_ENVQ_TEST_DOT: evaluate_dot(w, q, t, item); break;
    case AGES_ENVQ_TEST_TAGS: evaluate_tags(w, q, t, item); break;
    default: break;
    }
}

uint32_t test_requests_per_item(const World& w, const QueryInstance& q, const ages_envq_test_desc& t)
{
    switch (t.kind) {
    case AGES_ENVQ_TEST_TRACE:
    case AGES_ENVQ_TEST_PATHFINDING:
    case AGES_ENVQ_TEST_PATHFINDING_BATCH: return context_count(w, q, t.context);
    default: return 1;
    }
}

void test_request(const World& w, const QueryInstance& q, const ages_envq_test_desc& t, uint32_t i, uint32_t c,
                  ages_envq_host_request* r)
{
    const Item& item = q.items[i];
    const ages_envq_trace& trace = t.trace;
    r->channel = trace.channel;
    r->flags = trace.flags;
    r->a = item.pos;
    switch (t.kind) {
    case AGES_ENVQ_TEST_TRACE: {
        const ContextValue ctx = context_value(w, q, t.context, c, &item);
        const ages_vec3 at_item = dmath::add(item.pos, dmath::scale(w.space.up, value_of(q, t.v[1])));
        const ages_vec3 at_context = dmath::add(ctx.pos, dmath::scale(w.space.up, value_of(q, t.v[2])));
        const bool from_context = bool_of(q, t.v[0]);
        r->kind = AGES_ENVQ_REQ_TRACE_TEST;
        r->shape = trace.shape;
        r->a = from_context ? at_context : at_item;
        r->b = from_context ? at_item : at_context;
        r->extent = ages_vec3{ trace.extent_x, trace.extent_y, trace.extent_z };
        if (trace.shape == AGES_ENVQ_SHAPE_BOX) r->rot = w.space.rotation_to(dmath::sub(r->b, r->a));
        r->ignore_a = ctx.entity;
        r->ignore_b = item.entity;
        break;
    }
    case AGES_ENVQ_TEST_OVERLAP:
        r->kind = AGES_ENVQ_REQ_OVERLAP;
        r->shape = trace.shape;
        r->a = dmath::add(item.pos, t.overlap_offset);
        r->extent = ages_vec3{ trace.extent_x, trace.extent_y, trace.extent_z };
        r->ignore_a = (t.flags & AGES_ENVQ_TEST_SKIP_QUERIER) ? q.s.querier : 0;
        r->ignore_b = item.entity;
        break;
    case AGES_ENVQ_TEST_PROJECT: projection_request(w, trace, item.pos, r); break;
    case AGES_ENVQ_TEST_PATHFINDING:
    case AGES_ENVQ_TEST_PATHFINDING_BATCH: {
        const ages_vec3 from = context_value(w, q, t.context, c, &item).pos;
        const bool from_context = bool_of(q, t.v[0]);
        r->kind = AGES_ENVQ_REQ_PATH;
        r->a = from_context ? from : item.pos;
        r->b = from_context ? item.pos : from;
        r->filter = trace.nav_filter;
        r->flags = t.mode == AGES_ENVQ_PATH_COST ? AGES_ENVQ_REQF_PATH_COST : 0u;
        r->max_distance = q.s.test_param;
        break;
    }
    case AGES_ENVQ_TEST_VOLUME:
        r->kind = AGES_ENVQ_REQ_VOLUME;
        r->filter = t.host_test;
        r->flags = (trace.flags & AGES_ENVQ_TRACE_COMPLEX) ? AGES_ENVQ_REQF_COMPLEX_VOLUME : 0u;
        break;
    case AGES_ENVQ_TEST_HOST:
        r->kind = AGES_ENVQ_REQ_HOST_TEST;
        r->filter = t.host_test;
        r->flags = (t.flags & AGES_ENVQ_TEST_BOOL_RESULT) ? AGES_ENVQ_REQF_BOOL : 0u;
        r->ignore_b = item.entity;
        break;
    default: break;
    }
}

void test_result(const World& w, QueryInstance& q, const ages_envq_test_desc& t, uint32_t i, uint32_t,
                 const ages_envq_host_result& res)
{
    ItemAcc& a = q.s.acc;
    if (res.flags & AGES_ENVQ_RESF_SKIP) {
        acc_force(a, true, kSkippedValue);
        return;
    }
    const bool hit = res.hit != 0;
    switch (t.kind) {
    case AGES_ENVQ_TEST_TRACE:
    case AGES_ENVQ_TEST_OVERLAP:
    case AGES_ENVQ_TEST_VOLUME: acc_set_bool(a, t, hit, bool_of(q, t.bool_value)); break;
    case AGES_ENVQ_TEST_PROJECT: {
        ages_vec3 moved;
        const bool projected = projection_result(w, t.trace, res, &moved);
        // Only point items move; an entity keeps its pose.
        if (projected && q.items[i].type != AGES_ENVQ_ITEM_ENTITY) q.items[i].pos = moved;
        acc_set_bool(a, t, projected, bool_of(q, t.bool_value));
        break;
    }
    case AGES_ENVQ_TEST_PATHFINDING:
    case AGES_ENVQ_TEST_PATHFINDING_BATCH: {
        if (t.mode == AGES_ENVQ_PATH_EXIST) {
            acc_set_bool(a, t, hit, bool_of(q, t.bool_value));
            break;
        }
        const float value = hit && res.value < kBigNumber ? res.value : kBigNumber;
        acc_set_float(a, t, value, value_of(q, t.float_min), value_of(q, t.float_max));
        if (bool_of(q, t.v[1]) && value >= kBigNumber) acc_force(a, false, kSkippedValue);
        break;
    }
    case AGES_ENVQ_TEST_HOST:
        if (t.flags & AGES_ENVQ_TEST_BOOL_RESULT)
            acc_set_bool(a, t, hit, bool_of(q, t.bool_value));
        else
            acc_set_float(a, t, __builtin_isfinite(res.value) ? res.value : 0.0f, value_of(q, t.float_min),
                          value_of(q, t.float_max));
        break;
    default: break;
    }
}

}  // namespace envq
}  // namespace ages
