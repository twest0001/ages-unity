// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The "envq" library's ABI glue: descriptor, function table, argument
// validation, and forwarding of the perception entries to the other half
// (seam.hpp).

#include <stddef.h>
#include <string.h>

#include "query.hpp"
#include "state.hpp"
#include "templates.hpp"

namespace ages {
namespace envq {

World* world_new(ages_plugin_ctx& ctx, const ages_envq_world_desc& desc)
{
    World* w = ctx.host.create<World>(ctx.host, desc);
    if (!w) return nullptr;
    w->queries = queries_create(ctx.host);
    w->perception = w->queries ? perception_create(*w) : nullptr;
    if (!w->perception) {
        world_free(ctx, w);
        return nullptr;
    }
    return w;
}

void world_free(ages_plugin_ctx& ctx, World* w)
{
    if (!w) return;
    if (w->perception) perception_destroy(*w, w->perception);
    queries_destroy(w->queries);
    ctx.host.destroy(w);
}

void worlds_clear(ages_plugin_ctx& ctx)
{
    for (uint32_t i = 0; i < ctx.worlds.size(); ++i) world_free(ctx, ctx.worlds[i]);
    ctx.worlds.clear();
    ctx.world_pool.clear();
}

}  // namespace envq
}  // namespace ages

namespace {

using ages::Array;
using ages::Host;
using ages::envq::World;
namespace envq = ages::envq;

constexpr uint32_t kMaxRows = 1u << 20;  // sense events, views

// Resolves the context and world of a per-world call.
#define WORLD(w)                                 \
    if (!ctx) return AGES_ERR_INVALID_ARG;       \
    World* w = ctx->world(world);                \
    if (!w) return AGES_ERR_INVALID_HANDLE

// ---- worlds ------------------------------------------------------------------

ages_result AGES_CALL world_create(ages_plugin_ctx* ctx, const ages_envq_world_desc* desc, ages_envq_world* out_world)
{
    if (!ctx || !desc || !out_world) return AGES_ERR_INVALID_ARG;
    out_world->id = AGES_NULL_ID;
    ages_envq_world_desc d;
    const ages_result r = envq::world_resolve_desc(*desc, envq::Space(ctx->host.space()), &d);
    if (r != AGES_OK) return r;
    const uint64_t id = ctx->world_pool.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = ages::HandlePool::index(id);
    World* w = nullptr;
    if (index < ctx->worlds.size() || ctx->worlds.resize(index + 1)) w = envq::world_new(*ctx, d);
    if (!w) {
        ctx->world_pool.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    w->self.id = id;
    ctx->worlds[index] = w;
    out_world->id = id;
    return AGES_OK;
}

ages_result AGES_CALL world_destroy(ages_plugin_ctx* ctx, ages_envq_world world)
{
    WORLD(w);
    envq::world_free(*ctx, w);
    ctx->worlds[ages::HandlePool::index(world.id)] = nullptr;
    ctx->world_pool.free(world.id);
    return AGES_OK;
}

ages_result AGES_CALL tags_define(ages_plugin_ctx* ctx, ages_envq_world world, const ages_envq_tag_def* defs, uint32_t count)
{
    WORLD(w);
    if (!defs && count) return AGES_ERR_INVALID_ARG;
    return envq::world_tags_define(*w, defs, count);
}

ages_result AGES_CALL attitudes_set(ages_plugin_ctx* ctx, ages_envq_world world, const ages_envq_attitude* rows,
                                    uint32_t count)
{
    WORLD(w);
    if (!rows && count) return AGES_ERR_INVALID_ARG;
    return envq::world_attitudes_set(*w, rows, count);
}

// ---- entities ----------------------------------------------------------------

ages_result AGES_CALL entities_upsert(ages_plugin_ctx* ctx, ages_envq_world world, const ages_envq_entity_desc* rows,
                                      uint32_t count)
{
    WORLD(w);
    if (!rows && count) return AGES_ERR_INVALID_ARG;
    const ages_result r = envq::world_entities_upsert(*w, rows, count);
    if (r != AGES_OK) return r;
    // Every upserted id, new or replaced (flags or team may have changed).
    Array<uint64_t> ids(ctx->host, AGES_MEM_TEMP);
    if (!ids.resize(count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < count; ++i) ids[i] = rows[i].id;
    if (count) envq::perception_entities_added(*w, ids.data(), count);
    return AGES_OK;
}

ages_result AGES_CALL entities_remove(ages_plugin_ctx* ctx, ages_envq_world world, const uint64_t* ids, uint32_t count)
{
    WORLD(w);
    if (!ids && count) return AGES_ERR_INVALID_ARG;
    Array<uint64_t> removed(ctx->host, AGES_MEM_TEMP);
    const ages_result r = envq::world_entities_remove(*w, ids, count, &removed);
    if (r != AGES_OK) return r;
    if (!removed.empty()) envq::perception_entities_removed(*w, removed.data(), removed.size());
    return AGES_OK;
}

ages_result AGES_CALL entities_set_motion(ages_plugin_ctx* ctx, ages_envq_world world,
                                          const ages_envq_entity_motion* rows, uint32_t count)
{
    WORLD(w);
    if (!rows && count) return AGES_ERR_INVALID_ARG;
    return envq::world_entities_set_motion(*w, rows, count);
}

// ---- templates -----------------------------------------------------------------

// Index of the first template with an id >= `id`.
uint32_t template_at(const ages_plugin_ctx& ctx, uint64_t id)
{
    uint32_t lo = 0, hi = ctx.templates.size();
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        if (ctx.templates[mid]->id < id) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

envq::Template* find_template(const ages_plugin_ctx& ctx, uint64_t id)
{
    const uint32_t at = template_at(ctx, id);
    return at < ctx.templates.size() && ctx.templates[at]->id == id ? ctx.templates[at] : nullptr;
}

void drop_template(ages_plugin_ctx& ctx, envq::Template* t)
{
    for (uint32_t i = 0; i < ctx.worlds.size(); ++i)
        if (ctx.worlds[i]) envq::queries_template_removed(*ctx.worlds[i], t);
    ctx.host.destroy(t);
}

ages_result AGES_CALL template_register(ages_plugin_ctx* ctx, uint64_t template_id, const void* desc)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    envq::Template* t = nullptr;
    const ages_result r = envq::template_build(ctx->host, template_id, desc, &t);
    if (r != AGES_OK) return r;
    const uint32_t at = template_at(*ctx, template_id);
    if (at < ctx->templates.size() && ctx->templates[at]->id == template_id) {
        drop_template(*ctx, ctx->templates[at]);
        ctx->templates[at] = t;
        return AGES_OK;
    }
    if (ctx->templates.size() >= AGES_ENVQ_MAX_TEMPLATES || !ctx->templates.insert(at, t)) {
        ctx->host.destroy(t);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result AGES_CALL template_unregister(ages_plugin_ctx* ctx, uint64_t template_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    envq::Template* t = find_template(*ctx, template_id);
    if (!t) return AGES_ERR_NOT_FOUND;
    ctx->templates.remove_at(template_at(*ctx, template_id));
    drop_template(*ctx, t);
    return AGES_OK;
}

ages_result AGES_CALL template_info(ages_plugin_ctx* ctx, uint64_t template_id, ages_envq_template_info* out_info)
{
    if (!ctx || !out_info || out_info->size < 2 * sizeof(uint32_t)) return AGES_ERR_INVALID_ARG;
    const envq::Template* t = find_template(*ctx, template_id);
    if (!t) return AGES_ERR_NOT_FOUND;
    ages_envq_template_info info = t->info;
    if (out_info->size < info.size) info.size = out_info->size;
    memcpy(out_info, &info, info.size);
    return AGES_OK;
}

// ---- queries -------------------------------------------------------------------

ages_result AGES_CALL query_run(ages_plugin_ctx* ctx, ages_envq_world world, const ages_envq_run_desc* desc,
                                ages_envq_query* out_query)
{
    WORLD(w);
    if (!desc || !out_query) return AGES_ERR_INVALID_ARG;
    out_query->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_ENVQ_RUN_DESC_VERSION) return AGES_ERR_VERSION;
    const envq::Template* t = find_template(*ctx, desc->template_id);
    if (!t) return AGES_ERR_NOT_FOUND;
    return envq::query_run(*w, t, *desc, out_query);
}

ages_result AGES_CALL query_abort(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_query query)
{
    WORLD(w);
    return envq::query_abort(*w, query);
}

ages_result AGES_CALL query_release(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_query query)
{
    WORLD(w);
    return envq::query_release(*w, query);
}

ages_result AGES_CALL query_frame_begin(ages_plugin_ctx* ctx, ages_envq_world world, uint32_t* out_slot_count)
{
    WORLD(w);
    if (!out_slot_count) return AGES_ERR_INVALID_ARG;
    return envq::query_frame_begin(*w, out_slot_count);
}

ages_result AGES_CALL query_frame_slots(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_query* out_queries,
                                        uint32_t capacity, uint32_t* out_count)
{
    WORLD(w);
    if (!out_count || (!out_queries && capacity)) return AGES_ERR_INVALID_ARG;
    return envq::query_frame_slots(*w, out_queries, capacity, out_count);
}

ages_result AGES_CALL query_step_range(ages_plugin_ctx* ctx, const ages_envq_step_packet* packet, uint32_t begin,
                                       uint32_t end)
{
    if (!ctx || !packet || packet->size < sizeof(*packet)) return AGES_ERR_INVALID_ARG;
    if (packet->version != AGES_ENVQ_STEP_PACKET_VERSION) return AGES_ERR_VERSION;
    World* w = ctx->world(packet->world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    return envq::query_step_range(*w, *packet, begin, end);
}

ages_result AGES_CALL query_frame_end(ages_plugin_ctx* ctx, ages_envq_world world, uint32_t* out_finished)
{
    WORLD(w);
    return envq::query_frame_end(*w, out_finished);
}

ages_result AGES_CALL query_events_drain(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_query_event* out_events,
                                         uint32_t capacity, uint32_t* out_count)
{
    WORLD(w);
    if (!out_count || (!out_events && capacity)) return AGES_ERR_INVALID_ARG;
    return envq::query_events_drain(*w, out_events, capacity, out_count);
}

ages_result AGES_CALL query_info(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_query query,
                                 ages_envq_query_info* out_info)
{
    WORLD(w);
    if (!out_info) return AGES_ERR_INVALID_ARG;
    return envq::query_info(*w, query, out_info);
}

ages_result AGES_CALL query_results(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_query query,
                                    ages_envq_result_item* out_items, uint32_t capacity, uint32_t* out_count)
{
    WORLD(w);
    if (!out_count || (!out_items && capacity)) return AGES_ERR_INVALID_ARG;
    return envq::query_results(*w, query, out_items, capacity, out_count);
}

ages_result AGES_CALL query_debug_tests(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_query query,
                                        uint32_t* out_indices, uint32_t capacity, uint32_t* out_count)
{
    WORLD(w);
    if (!out_count || (!out_indices && capacity)) return AGES_ERR_INVALID_ARG;
    return envq::query_debug_tests(*w, query, out_indices, capacity, out_count);
}

ages_result AGES_CALL query_debug_items(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_query query,
                                        ages_envq_debug_item* out_items, uint32_t item_capacity, float* out_values,
                                        uint64_t value_capacity, uint32_t* out_count)
{
    WORLD(w);
    if (!out_count || (!out_items && item_capacity) || (!out_values && value_capacity)) return AGES_ERR_INVALID_ARG;
    return envq::query_debug_items(*w, query, out_items, item_capacity, out_values, value_capacity, out_count);
}

// ---- perception (forwarded) ----------------------------------------------------

ages_result AGES_CALL listener_create(ages_plugin_ctx* ctx, ages_envq_world world, const ages_envq_listener_desc* desc,
                                      ages_envq_listener* out_listener)
{
    WORLD(w);
    if (!desc || !out_listener) return AGES_ERR_INVALID_ARG;
    out_listener->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc) || !desc->config) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_ENVQ_LISTENER_DESC_VERSION) return AGES_ERR_VERSION;
    return envq::perception_listener_create(*w, *desc, out_listener);
}

ages_result AGES_CALL listener_destroy(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_listener listener)
{
    WORLD(w);
    return envq::perception_listener_destroy(*w, listener);
}

ages_result AGES_CALL listener_configure(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_listener listener,
                                         uint32_t team, const void* config)
{
    WORLD(w);
    return envq::perception_listener_configure(*w, listener, team, config);
}

ages_result AGES_CALL listeners_set_view(ages_plugin_ctx* ctx, ages_envq_world world, const ages_envq_listener_view* views,
                                         uint32_t count)
{
    WORLD(w);
    if ((!views && count) || count > kMaxRows) return AGES_ERR_INVALID_ARG;
    return envq::perception_listeners_set_view(*w, views, count);
}

ages_result AGES_CALL listener_forget(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_listener listener,
                                      uint64_t entity)
{
    WORLD(w);
    return envq::perception_listener_forget(*w, listener, entity);
}

ages_result AGES_CALL listener_known(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_listener listener,
                                     ages_envq_perception_event* out_rows, uint32_t capacity, uint32_t* out_count)
{
    WORLD(w);
    if (!out_count || (!out_rows && capacity)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    return envq::perception_listener_known(*w, listener, out_rows, capacity, out_count);
}

ages_result AGES_CALL sense_events_push(ages_plugin_ctx* ctx, ages_envq_world world, const ages_envq_sense_event* events,
                                        uint32_t count)
{
    WORLD(w);
    if ((!events && count) || count > kMaxRows) return AGES_ERR_INVALID_ARG;
    return envq::perception_sense_events_push(*w, events, count);
}

ages_result AGES_CALL perception_update_begin(ages_plugin_ctx* ctx, ages_envq_world world, float dt,
                                              ages_envq_los_request* out_requests, uint32_t capacity, uint32_t* out_count)
{
    WORLD(w);
    if (!out_count || (!out_requests && capacity) || !(dt >= 0.0f) || !__builtin_isfinite(dt)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    return envq::perception_update_begin(*w, dt, out_requests, capacity, out_count);
}

ages_result AGES_CALL perception_update_end(ages_plugin_ctx* ctx, ages_envq_world world,
                                            const ages_envq_los_result* results, uint32_t count)
{
    WORLD(w);
    if (!results && count) return AGES_ERR_INVALID_ARG;
    return envq::perception_update_end(*w, results, count);
}

ages_result AGES_CALL perception_events_drain(ages_plugin_ctx* ctx, ages_envq_world world,
                                              ages_envq_perception_event* out_events, uint32_t capacity,
                                              uint32_t* out_count)
{
    WORLD(w);
    if (!out_count || (!out_events && capacity)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    return envq::perception_events_drain(*w, out_events, capacity, out_count);
}

#undef WORLD

// ---- plugin ------------------------------------------------------------------

const ages_envq_api kApi = {
    sizeof(ages_envq_api), AGES_ENVQ_API_MINOR,
    world_create, world_destroy, tags_define, attitudes_set,
    entities_upsert, entities_remove, entities_set_motion,
    template_register, template_unregister, template_info,
    query_run, query_abort, query_release,
    query_frame_begin, query_frame_slots, query_step_range, query_frame_end,
    query_events_drain, query_info, query_results, query_debug_tests, query_debug_items,
    listener_create, listener_destroy, listener_configure, listeners_set_view, listener_forget, listener_known,
    sense_events_push, perception_update_begin, perception_update_end, perception_events_drain,
};

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    return ctx ? envq::envq_state_save(*ctx, out) : AGES_ERR_INVALID_ARG;
}
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    return ctx ? envq::envq_state_load(*ctx, blob, size) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < offsetof(ages_host_api, flags) || !host->space
        || !(host->space->meters_per_unit > 0.0f))
        return AGES_ERR_INVALID_ARG;
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    envq::worlds_clear(*ctx);
    for (uint32_t i = 0; i < ctx->templates.size(); ++i) ctx->host.destroy(ctx->templates[i]);
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    static const struct {
        const char* key;
        int64_t value;
    } kLimits[] = {
        { "max_worlds", AGES_ENVQ_MAX_WORLDS },
        { "max_entities", AGES_ENVQ_MAX_ENTITIES },
        { "max_queries", AGES_ENVQ_MAX_QUERIES },
        { "max_listeners", AGES_ENVQ_MAX_LISTENERS },
        { "max_context_values", AGES_ENVQ_MAX_CONTEXT_VALUES },
        { "max_params", AGES_ENVQ_MAX_PARAMS },
        { "max_templates", AGES_ENVQ_MAX_TEMPLATES },
    };
    for (const auto& l : kLimits) {
        if (strcmp(l.key, key) == 0) {
            *out = l.value;
            return AGES_OK;
        }
    }
    return AGES_ERR_NOT_FOUND;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "envq", AGES_BUILD_ID, AGES_ENVQ_API_MAJOR, AGES_ENVQ_API_MINOR,
    AGES_ENVQ_STATE_SCHEMA, AGES_ENVQ_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace

AGES_PLUGIN_ENTRY(envq) { return host_abi_major == AGES_ABI_MAJOR ? &kDesc : nullptr; }
