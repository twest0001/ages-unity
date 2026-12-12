// Copyright (c) Tanner West. SPDX-License-Identifier: MIT

#include "query.hpp"

#include <string.h>

namespace ages {
namespace envq {

// ---- values and contexts (declared in epic/query/types.hpp) ---------------------

float value_of(const QueryInstance& q, const ages_envq_value& v)
{
    if (!v.param) return v.value;
    for (uint32_t i = 0; i < q.params.size(); ++i)
        if (q.params[i].name == v.param) return q.params[i].value;
    // A missing parameter reads as 0 (5.9) and is reported. Only the instance's
    // own slot reads its values during a step, and no instance is const storage.
    const_cast<QueryInstance&>(q).s.info_flags |= AGES_ENVQ_QINFO_MISSING_PARAM;
    return 0.0f;
}

int32_t int_of(const QueryInstance& q, const ages_envq_value& v)
{
    const float f = value_of(q, v);
    if (!(f > -2.0e9f && f < 2.0e9f)) return 0;
    return static_cast<int32_t>(f);
}

namespace {

// Index of the first value of `context` in the sorted list.
uint32_t context_first(const QueryInstance& q, uint32_t context)
{
    uint32_t lo = 0, hi = q.contexts.size();
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        if (q.contexts[mid].context < context) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

}  // namespace

uint32_t context_count(const World&, const QueryInstance& q, uint32_t context)
{
    if (context == AGES_ENVQ_CTX_QUERIER || context == AGES_ENVQ_CTX_ITEM) return 1;
    if (context < AGES_ENVQ_CTX_FIRST_HOST) return 0;
    uint32_t i = context_first(q, context);
    uint32_t n = 0;
    while (i < q.contexts.size() && q.contexts[i].context == context) ++i, ++n;
    return n;
}

ContextValue context_value(const World& w, const QueryInstance& q, uint32_t context, uint32_t k, const Item* item)
{
    ContextValue out = { ages_vec3{ 0.0f, 0.0f, 0.0f }, dmath::quat_identity(), 0 };
    if (context == AGES_ENVQ_CTX_QUERIER) {
        const Entity* e = q.s.querier_live ? world_entity_find(w, q.s.querier) : nullptr;
        out.pos = e ? e->pos : q.s.querier_pos;
        out.rot = e ? e->rot : q.s.querier_rot;
        out.entity = q.s.querier;
    } else if (context == AGES_ENVQ_CTX_ITEM) {
        if (item) {
            out.pos = item->pos;
            out.rot = item->rot;
            out.entity = item->entity;
        }
    } else {
        const uint32_t i = context_first(q, context) + k;
        if (i < q.contexts.size() && q.contexts[i].context == context) {
            const ages_envq_context_value& v = q.contexts[i];
            out.pos = v.pos;
            if (v.flags & AGES_ENVQ_CTXV_HAS_ROTATION) out.rot = v.rot;
            if (v.flags & AGES_ENVQ_CTXV_HAS_ENTITY) out.entity = v.entity;
        }
    }
    return out;
}

// ---- lifetime ------------------------------------------------------------------

QueryWorld* queries_create(Host host) { return host.create<QueryWorld>(host); }

void queries_destroy(QueryWorld* queries)
{
    if (!queries) return;
    for (uint32_t i = 0; i < queries->instances.size(); ++i) queries->host.destroy(queries->instances[i]);
    const Host host = queries->host;
    host.destroy(queries);
}

void queries_template_removed(World& world, const Template* tpl)
{
    QueryWorld& qw = *world.queries;
    for (uint32_t i = 0; i < qw.instances.size(); ++i) {
        QueryInstance* q = qw.instances[i];
        if (!q || q->tpl != tpl) continue;
        if (q->s.status == AGES_ENVQ_STATUS_PROCESSING) {
            q->s.status = AGES_ENVQ_STATUS_ABORTED;
            q->s.pending_count = 0;
        }
        q->tpl = nullptr;
    }
}

namespace {

bool finite3(ages_vec3 v)
{
    return __builtin_isfinite(v.x) && __builtin_isfinite(v.y) && __builtin_isfinite(v.z);
}

bool finite4(ages_quat q)
{
    return __builtin_isfinite(q.x) && __builtin_isfinite(q.y) && __builtin_isfinite(q.z) && __builtin_isfinite(q.w);
}

// Reserves everything a step may need. MAIN.
bool reserve_instance(const World& world, QueryInstance& q)
{
    const Template& tpl = *q.tpl;
    uint64_t largest = 0;
    uint64_t perceived = 0;
    uint32_t tests = 0;
    for (uint32_t o = 0; o < tpl.options.size(); ++o) {
        const OptionPlan& plan = tpl.options[o];
        uint64_t sum = 0;
        for (uint32_t l = 0; l < plan.leaf_count; ++l) {
            const ages_envq_generator_desc& g = tpl.gens[tpl.leaves[plan.leaf_first + l]];
            uint64_t bound = generator_bound(world, q, g);
            if (bound > AGES_ENVQ_MAX_ENTITIES) bound = AGES_ENVQ_MAX_ENTITIES;
            if (g.kind == AGES_ENVQ_GEN_PERCEIVED && bound > perceived) perceived = bound;
            sum += bound;
        }
        if (sum > largest) largest = sum;
        if (plan.test_count > tests) tests = plan.test_count;
    }
    const uint32_t cap = largest < tpl.max_items ? uint32_t(largest) : tpl.max_items;
    q.s.item_cap = cap;
    q.s.test_cap = tests;
    if (!q.items.reserve(cap) || !q.values.reserve(cap) || !q.ids.resize(uint32_t(perceived))) return false;
    if (q.debug()) {
        const uint64_t floats = uint64_t(cap) * tests * 2;
        if (floats > (1u << 24)) return false;
        if (!q.debug_values.resize(uint32_t(floats)) || !q.failed.resize(cap) || !q.debug_scores.resize(cap))
            return false;
    }
    return true;
}

}  // namespace

ages_result query_run(World& world, const Template* tpl, const ages_envq_run_desc& desc, ages_envq_query* out)
{
    if (desc.mode < 0 || desc.mode >= AGES_ENVQ_RUN_MODE_COUNT || (desc.flags & ~AGES_ENVQ_RUN_DEBUG)
        || desc.querier_team > 255 || desc.param_count > AGES_ENVQ_MAX_PARAMS
        || desc.context_count > AGES_ENVQ_MAX_CONTEXT_VALUES || (!desc.params && desc.param_count)
        || (!desc.contexts && desc.context_count) || !finite3(desc.querier_pos) || !finite4(desc.querier_rot))
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < desc.param_count; ++i)
        if (!__builtin_isfinite(desc.params[i].value)) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < desc.context_count; ++i) {
        const ages_envq_context_value& v = desc.contexts[i];
        if (v.context < AGES_ENVQ_CTX_FIRST_HOST || !finite3(v.pos) || !finite4(v.rot)) return AGES_ERR_INVALID_ARG;
    }

    QueryWorld& qw = *world.queries;
    const uint64_t id = qw.pool.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = HandlePool::index(id);
    QueryInstance* q = nullptr;
    // One event slot per instance, so that a frame end can report every query.
    if ((index < qw.instances.size() || qw.instances.resize(index + 1))
        && qw.events.reserve(qw.events.size() + qw.pool.size()) && qw.slots.reserve(qw.pool.size()))
        q = world.host.create<QueryInstance>(world.host);
    bool ok = q != nullptr;
    if (ok) {
        QueryState& s = q->s;
        q->tpl = tpl;
        s.handle = id;
        s.template_id = tpl->id;
        s.template_hash = tpl->hash;
        s.listener = desc.listener.id;
        s.user = desc.user;
        s.seed = desc.seed;
        s.querier = desc.querier;
        const Entity* e = desc.querier ? world_entity_find(world, desc.querier) : nullptr;
        s.querier_live = e ? 1 : 0;
        s.querier_pos = e ? e->pos : desc.querier_pos;
        s.querier_rot = e ? e->rot : dmath::quat_normalize(desc.querier_rot);
        s.mode = desc.mode;
        s.run_flags = desc.flags;
        s.status = AGES_ENVQ_STATUS_PROCESSING;
        s.rng.seed(world.desc.seed * 0x9E3779B97F4A7C15ull ^ (desc.seed ? desc.seed : id));
        ok = q->params.append(desc.params, desc.param_count) && q->contexts.reserve(desc.context_count);
        // Sorted by context id, authored order within one (insertion sort is stable).
        for (uint32_t i = 0; ok && i < desc.context_count; ++i) {
            ages_envq_context_value v = desc.contexts[i];
            v._pad0 = 0.0f;
            v.rot = dmath::quat_normalize(v.rot);
            uint32_t at = q->contexts.size();
            while (at > 0 && q->contexts[at - 1].context > v.context) --at;
            ok = q->contexts.insert(at, v);
        }
        ok = ok && reserve_instance(world, *q);
    }
    if (!ok) {
        world.host.destroy(q);
        qw.pool.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    qw.instances[index] = q;
    out->id = id;
    return AGES_OK;
}

ages_result query_abort(World& world, ages_envq_query query)
{
    QueryInstance* q = world.queries->find(query.id);
    if (!q) return AGES_ERR_INVALID_HANDLE;
    if (q->s.status == AGES_ENVQ_STATUS_PROCESSING) {
        q->s.status = AGES_ENVQ_STATUS_ABORTED;
        q->s.pending_count = 0;
    }
    return AGES_OK;
}

ages_result query_release(World& world, ages_envq_query query)
{
    QueryWorld& qw = *world.queries;
    QueryInstance* q = qw.find(query.id);
    if (!q) return AGES_ERR_INVALID_HANDLE;
    world.host.destroy(q);
    qw.instances[HandlePool::index(query.id)] = nullptr;
    qw.pool.free(query.id);
    return AGES_OK;
}

// ---- frames --------------------------------------------------------------------

ages_result query_frame_begin(World& world, uint32_t* out_slot_count)
{
    QueryWorld& qw = *world.queries;
    *out_slot_count = 0;
    qw.slots.clear();
    const uint32_t n = qw.instances.size();
    if (!qw.slots.reserve(qw.pool.size())) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t limit = world.desc.max_queries_per_frame;
    const uint32_t first = qw.next_index < n ? qw.next_index : 0;
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t index = (first + k) % n;
        QueryInstance* q = qw.instances[index];
        if (!q || q->s.status != AGES_ENVQ_STATUS_PROCESSING) continue;
        if (q->s.querier_live && !world_entity_find(world, q->s.querier)) {
            q->s.status = AGES_ENVQ_STATUS_OWNER_LOST;
            continue;
        }
        if (limit && qw.slots.size() >= limit) break;
        q->s.pending_count = 0;  // anything unanswered is asked again
        q->s.budget_used = 0;
        ++q->s.frames;
        qw.slots.push(q->s.handle);
        qw.next_index = index + 1;
    }
    *out_slot_count = qw.slots.size();
    return AGES_OK;
}

ages_result query_frame_slots(const World& world, ages_envq_query* out, uint32_t capacity, uint32_t* out_count)
{
    const QueryWorld& qw = *world.queries;
    *out_count = qw.slots.size();
    if (capacity < qw.slots.size()) return AGES_ERR_BUFFER_TOO_SMALL;
    for (uint32_t i = 0; i < qw.slots.size(); ++i) out[i].id = qw.slots[i];
    return AGES_OK;
}

ages_result query_step_range(World& world, const ages_envq_step_packet& p, uint32_t begin, uint32_t end)
{
    QueryWorld& qw = *world.queries;
    const uint32_t slots = qw.slots.size();
    const uint64_t cap = p.request_capacity;
    if (begin > end || end > slots || cap == 0 || cap > (1u << 20)) return AGES_ERR_INVALID_ARG;
    if (begin == end) return AGES_OK;
    if (!p.requests.data || p.requests.stride != sizeof(ages_envq_host_request) || p.requests.count < slots * cap
        || !p.request_counts.data || p.request_counts.stride != sizeof(uint32_t) || p.request_counts.count < slots
        || (p.results.data && p.results.stride != sizeof(ages_envq_host_result)))
        return AGES_ERR_INVALID_ARG;
    ages_envq_host_request* requests = static_cast<ages_envq_host_request*>(p.requests.data);
    const ages_envq_host_result* results = static_cast<const ages_envq_host_result*>(p.results.data);
    uint32_t* counts = static_cast<uint32_t*>(p.request_counts.data);
    for (uint32_t slot = begin; slot < end; ++slot) {
        counts[slot] = 0;
        QueryInstance* q = qw.find(qw.slots[slot]);
        if (!q || !q->tpl || q->s.status != AGES_ENVQ_STATUS_PROCESSING) continue;
        if (q->s.querier_live && !world_entity_find(world, q->s.querier)) {
            q->s.status = AGES_ENVQ_STATUS_OWNER_LOST;
            continue;
        }
        if (p.round == 0) {
            q->s.budget_used = 0;
            q->s.pending_count = 0;
        }
        StepIo io = {};
        io.requests = requests + slot * cap;
        io.capacity = p.request_capacity;
        io.slot = slot;
        if (p.round > 0 && results && p.results.count >= slot * cap + q->s.pending_count)
            io.results = results + slot * cap;
        const uint64_t budget = !p.item_budget ? UINT64_MAX
                                : q->s.budget_used < p.item_budget ? p.item_budget - q->s.budget_used
                                                                   : 0;
        io.budget = budget;
        query_step(world, *q, io);
        q->s.budget_used += budget - io.budget;
        counts[slot] = io.count;
    }
    return AGES_OK;
}

ages_result query_frame_end(World& world, uint32_t* out_finished)
{
    QueryWorld& qw = *world.queries;
    uint32_t finished = 0;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < qw.instances.size(); ++i) {
        QueryInstance* q = qw.instances[i];
        if (!q) continue;
        q->s.pending_count = 0;
        if (q->s.status == AGES_ENVQ_STATUS_PROCESSING || q->s.reported) continue;
        const ages_envq_query_event e = { { q->s.handle }, q->s.user, q->s.status, q->s.result_count };
        if (!qw.events.push(e)) {
            result = AGES_ERR_OUT_OF_MEMORY;  // reported at a later frame end
            continue;
        }
        q->s.reported = 1;
        ++finished;
    }
    qw.slots.clear();
    if (out_finished) *out_finished = finished;
    return result;
}

// ---- outputs -------------------------------------------------------------------

ages_result query_events_drain(World& world, ages_envq_query_event* out, uint32_t capacity, uint32_t* out_count)
{
    Array<ages_envq_query_event>& events = world.queries->events;
    const uint32_t n = events.size() < capacity ? events.size() : capacity;
    if (n) {
        memcpy(out, events.data(), size_t(n) * sizeof(*out));
        memmove(events.data(), events.data() + n, size_t(events.size() - n) * sizeof(*out));
        events.resize(events.size() - n);
    }
    *out_count = n;
    return AGES_OK;
}

ages_result query_info(const World& world, ages_envq_query query, ages_envq_query_info* out)
{
    const QueryInstance* q = world.queries->find(query.id);
    if (!q) return AGES_ERR_INVALID_HANDLE;
    if (out->size < 2 * sizeof(uint32_t)) return AGES_ERR_INVALID_ARG;
    ages_envq_query_info info = {};
    info.size = out->size < sizeof(info) ? out->size : uint32_t(sizeof(info));
    info.version = AGES_ENVQ_QUERY_INFO_VERSION;
    info.status = q->s.status;
    info.mode = q->s.mode;
    info.option_index = q->s.option;
    info.item_count = q->s.status == AGES_ENVQ_STATUS_SUCCESS ? q->s.result_count : 0;
    info.template_id = q->s.template_id;
    info.user = q->s.user;
    info.frames = q->s.frames;
    info.host_requests = q->s.host_requests;
    info.flags = q->s.info_flags;
    memcpy(out, &info, info.size);
    return AGES_OK;
}

ages_result query_results(const World& world, ages_envq_query query, ages_envq_result_item* out, uint32_t capacity,
                          uint32_t* out_count)
{
    *out_count = 0;
    const QueryInstance* q = world.queries->find(query.id);
    if (!q) return AGES_ERR_INVALID_HANDLE;
    if (q->s.status == AGES_ENVQ_STATUS_PROCESSING) return AGES_ERR_STATE;
    const uint32_t n = q->s.status == AGES_ENVQ_STATUS_SUCCESS ? q->s.result_count : 0;
    *out_count = n;
    if (capacity < n) return AGES_ERR_BUFFER_TOO_SMALL;
    for (uint32_t i = 0; i < n; ++i) {
        const Item& item = q->items[i];
        ages_envq_result_item r = {};
        r.pos = item.pos;
        r.score = item.score;
        r.rot = item.rot;
        r.entity = item.entity;
        r.item_type = item.type;
        out[i] = r;
    }
    return AGES_OK;
}

namespace {

// The debug data exists once a RUN_DEBUG query finished and its template lives.
ages_result debug_instance(const World& world, ages_envq_query query, const QueryInstance** out)
{
    const QueryInstance* q = world.queries->find(query.id);
    if (!q) return AGES_ERR_INVALID_HANDLE;
    if (!q->debug() || !q->tpl
        || (q->s.status != AGES_ENVQ_STATUS_SUCCESS && q->s.status != AGES_ENVQ_STATUS_FAILED))
        return AGES_ERR_STATE;
    *out = q;
    return AGES_OK;
}

}  // namespace

ages_result query_debug_tests(const World& world, ages_envq_query query, uint32_t* out, uint32_t capacity,
                              uint32_t* out_count)
{
    *out_count = 0;
    const QueryInstance* q = nullptr;
    const ages_result r = debug_instance(world, query, &q);
    if (r != AGES_OK) return r;
    const OptionPlan& plan = q->tpl->options[q->s.option];
    *out_count = plan.test_count;
    if (capacity < plan.test_count) return AGES_ERR_BUFFER_TOO_SMALL;
    const Array<uint32_t>& order = q->s.mode == AGES_ENVQ_RUN_SINGLE_BEST ? q->tpl->order_single : q->tpl->order_all;
    for (uint32_t i = 0; i < plan.test_count; ++i) out[i] = order[plan.order_first + i];
    return AGES_OK;
}

ages_result query_debug_items(const World& world, ages_envq_query query, ages_envq_debug_item* out_items,
                              uint32_t item_capacity, float* out_values, uint64_t value_capacity, uint32_t* out_count)
{
    *out_count = 0;
    const QueryInstance* q = nullptr;
    const ages_result r = debug_instance(world, query, &q);
    if (r != AGES_OK) return r;
    const uint32_t n = q->items.size();
    const uint32_t tests = q->tpl->options[q->s.option].test_count;
    *out_count = n;
    if (item_capacity < n || value_capacity < uint64_t(n) * tests * 2) return AGES_ERR_BUFFER_TOO_SMALL;
    for (uint32_t i = 0; i < n; ++i) {
        const Item& item = q->items[i];
        ages_envq_debug_item d = {};
        d.item = item.index;
        d.failed_test = q->failed[item.index];
        d.score = q->debug_scores[item.index];
        d.valid = item.discarded ? 0 : 1;
        d.pos = item.pos;
        d.entity = item.entity;
        out_items[item.index] = d;
        for (uint32_t t = 0; t < tests; ++t) {
            const uint32_t from = (item.index * q->s.test_cap + t) * 2;
            out_values[(item.index * tests + t) * 2] = q->debug_values[from];
            out_values[(item.index * tests + t) * 2 + 1] = q->debug_values[from + 1];
        }
    }
    return AGES_OK;
}

}  // namespace envq
}  // namespace ages
