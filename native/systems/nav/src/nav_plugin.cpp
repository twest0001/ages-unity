// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "nav" plugin: descriptor, function table, world and asset registries, and
// state. Entries that need the navmesh library are declared in nav_plugin.hpp.
// Not compiled.
#include <float.h>
#include <math.h>
#include <string.h>

#include "DetourNavMesh.h"

#include "nav_navmesh.hpp"
#include "nav_plugin.hpp"

namespace ages {
namespace nav {
namespace {

constexpr uint32_t kChunkWorlds = AGES_FOURCC('N', 'V', 'W', 'S');
constexpr uint32_t kChunkWorld = AGES_FOURCC('N', 'V', 'W', 'D');
constexpr uint32_t kChunkAgents = AGES_FOURCC('N', 'V', 'A', 'G');

ages_result check_desc(const ages_nav_world_desc& d)
{
    if (d.size < sizeof(d)) return AGES_ERR_INVALID_ARG;
    if (d.version != AGES_NAV_STRUCT_VERSION) return AGES_ERR_VERSION;
    if (!finite(d.origin) || d.max_tiles == 0 || d.max_polys_per_tile == 0 || d.max_agents == 0 ||
        d.max_agents > AGES_NAV_MAX_AGENTS || d.max_links == 0 || d.max_links > AGES_NAV_MAX_LINKS)
        return AGES_ERR_INVALID_ARG;
    // Detour packs tile and polygon numbers into a 32-bit reference and needs 10 bits of salt.
    uint32_t bits = 0;
    for (uint64_t v = 1; v < d.max_tiles; v <<= 1) ++bits;
    for (uint64_t v = 1; v < d.max_polys_per_tile; v <<= 1) ++bits;
    if (bits > 22) return AGES_ERR_INVALID_ARG;
    return check_settings(&d.settings);
}

// ---- defaults ------------------------------------------------------------------
ages_result AGES_CALL api_settings_default(ages_plugin_ctx* ctx, ages_nav_settings* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    default_settings(out);
    return AGES_OK;
}
ages_result AGES_CALL api_avoid_params_default(ages_plugin_ctx* ctx, ages_nav_avoid_params* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    ages_nav_epic_avoid_params_default(out);
    return AGES_OK;
}
ages_result AGES_CALL api_agent_params_default(ages_plugin_ctx* ctx, ages_nav_agent_params* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    default_agent_params(out);
    return AGES_OK;
}
ages_result AGES_CALL api_filter_default(ages_plugin_ctx* ctx, ages_nav_filter* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    default_filter(out);
    return AGES_OK;
}

// ---- worlds ----------------------------------------------------------------------
ages_result AGES_CALL api_world_create(ages_plugin_ctx* ctx, const ages_nav_world_desc* desc, ages_nav_world* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    ages_nav_world_desc d = *desc;  // with its "0 = default" fields resolved
    if (!d.max_tiles) d.max_tiles = 1024;
    if (!d.max_polys_per_tile) d.max_polys_per_tile = 4096;
    if (!d.max_agents) d.max_agents = 1024;
    if (!d.max_links) d.max_links = 1024;
    const ages_result r = check_desc(d);
    if (r != AGES_OK) return r;
    if (ctx->worlds.size() >= AGES_NAV_MAX_WORLDS) return AGES_ERR_STATE;
    World* w = ctx->host.create<World>();
    if (!w || !w->init(ctx->host, d)) {
        ctx->host.destroy(w);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    const uint64_t id = ctx->worlds.alloc();
    const uint32_t index = HandlePool::index(id);
    if (id == AGES_NULL_ID || (index >= ctx->world_data.size() && !ctx->world_data.resize(index + 1))) {
        if (id != AGES_NULL_ID) ctx->worlds.free(id);
        ctx->host.destroy(w);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->world_data[index] = w;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL api_world_destroy(ages_plugin_ctx* ctx, ages_nav_world world)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    ctx->host.destroy(w);
    ctx->world_data[HandlePool::index(world.id)] = nullptr;
    ctx->worlds.free(world.id);
    return AGES_OK;
}

// Resolves ctx and world for the entries below.
#define NAV_WORLD(ctx, handle)                    \
    if (!(ctx)) return AGES_ERR_INVALID_ARG;      \
    World* w = (ctx)->world(handle);              \
    if (!w) return AGES_ERR_INVALID_HANDLE

ages_result AGES_CALL api_world_get_info(ages_plugin_ctx* ctx, ages_nav_world world, ages_nav_world_info* out)
{
    NAV_WORLD(ctx, world);
    if (!out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_NAV_STRUCT_VERSION) return AGES_ERR_VERSION;
    ages_nav_world_info i = {};
    i.size = sizeof(i);
    i.version = AGES_NAV_STRUCT_VERSION;
    i.agent_count = w->agents.size();
    i.link_count = w->links.size();
    i.max_events = i.agent_count * AGES_NAV_MAX_EVENTS_PER_AGENT;
    i.settings_hash = settings_hash(w->desc.settings);
    if (w->nav) {
        const dtNavMesh* mesh = w->nav->mesh;
        float lo[3] = {FLT_MAX, FLT_MAX, FLT_MAX}, hi[3] = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
        for (int t = 0; t < mesh->getMaxTiles(); ++t) {
            const dtMeshTile* tile = mesh->getTile(t);
            if (!tile || !tile->header) continue;
            ++i.tile_count;
            i.poly_count += uint32_t(tile->header->polyCount);
            i.tile_bytes += uint64_t(tile->dataSize);
            for (int k = 0; k < 3; ++k) {
                lo[k] = fminf(lo[k], tile->header->bmin[k]);
                hi[k] = fmaxf(hi[k], tile->header->bmax[k]);
            }
        }
        if (i.tile_count) {
            i.bounds_min = ctx->space.to_host(lo);
            i.bounds_max = ctx->space.to_host(hi);
        }
    }
    *out = i;
    return AGES_OK;
}

ages_result AGES_CALL api_world_set_filter(ages_plugin_ctx* ctx, ages_nav_world world, uint32_t slot,
                                           const ages_nav_filter* filter)
{
    NAV_WORLD(ctx, world);
    if (w->frame_open) return AGES_ERR_STATE;
    if (slot >= AGES_NAV_MAX_FILTERS) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_filter(filter);
    if (r != AGES_OK) return r;
    w->filters[slot] = *filter;
    w->filters[slot].size = sizeof(*filter);
    return AGES_OK;
}

ages_result AGES_CALL api_world_set_avoid_profile(ages_plugin_ctx* ctx, ages_nav_world world, uint32_t slot,
                                                  const ages_nav_avoid_params* params)
{
    NAV_WORLD(ctx, world);
    if (w->frame_open) return AGES_ERR_STATE;
    if (slot >= AGES_NAV_MAX_AVOID_PROFILES || !params || params->size < sizeof(*params)) return AGES_ERR_INVALID_ARG;
    if (params->version != AGES_NAV_STRUCT_VERSION) return AGES_ERR_VERSION;
    w->avoid[slot] = *params;
    w->avoid[slot].size = sizeof(*params);
    ages_nav_epic_avoid_params_validate(&w->avoid[slot]);
    return AGES_OK;
}

// ---- assets ----------------------------------------------------------------------
ages_result AGES_CALL api_asset_register(ages_plugin_ctx* ctx, uint64_t asset_id, const void* blob, uint64_t size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < ctx->assets.size(); ++i) {
        const Asset& a = ctx->assets[i];
        if (a.id != asset_id) continue;
        return a.size == size && !memcmp(a.blob, blob, size) ? AGES_OK : AGES_ERR_STATE;
    }
    AssetView view;
    const ages_result r = open_asset(blob, size, &view);
    if (r != AGES_OK) return r;
    uint8_t* copy = static_cast<uint8_t*>(ctx->host.alloc_bytes(size, 8, AGES_MEM_ASSET));
    if (!copy) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(copy, blob, size);
    const Asset a = {asset_id, copy, size, 0, 0};
    if (!ctx->assets.push(a)) {
        ctx->host.free(copy);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result AGES_CALL api_asset_unregister(ages_plugin_ctx* ctx, uint64_t asset_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < ctx->assets.size(); ++i) {
        if (ctx->assets[i].id != asset_id) continue;
        if (ctx->assets[i].users) return AGES_ERR_STATE;
        ctx->host.free(ctx->assets[i].blob);
        ctx->assets.remove_at(i);
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

// ---- links and agents ------------------------------------------------------------
ages_result AGES_CALL api_link_add(ages_plugin_ctx* ctx, ages_nav_world world, const ages_nav_link_desc* desc,
                                   ages_nav_link* out)
{
    NAV_WORLD(ctx, world);
    return link_add(*w, desc, out);
}
ages_result AGES_CALL api_link_remove(ages_plugin_ctx* ctx, ages_nav_world world, ages_nav_link link)
{
    NAV_WORLD(ctx, world);
    return link_remove(*w, link);
}
ages_result AGES_CALL api_link_set_enabled(ages_plugin_ctx* ctx, ages_nav_world world, ages_nav_link link,
                                           uint32_t enabled)
{
    NAV_WORLD(ctx, world);
    return link_set_enabled(*w, link, enabled);
}
ages_result AGES_CALL api_agent_add(ages_plugin_ctx* ctx, ages_nav_world world, const ages_nav_agent_params* params,
                                    const ages_vec3* position, ages_nav_agent* out)
{
    NAV_WORLD(ctx, world);
    return agent_add(*w, params, position, out);
}
ages_result AGES_CALL api_agent_remove(ages_plugin_ctx* ctx, ages_nav_world world, ages_nav_agent agent)
{
    NAV_WORLD(ctx, world);
    return agent_remove(*w, agent);
}
ages_result AGES_CALL api_agent_set_params(ages_plugin_ctx* ctx, ages_nav_world world, ages_nav_agent agent,
                                           const ages_nav_agent_params* params)
{
    NAV_WORLD(ctx, world);
    return agent_set_params(*w, agent, params);
}
ages_result AGES_CALL api_agents_move(ages_plugin_ctx* ctx, ages_nav_world world, ages_cview moves)
{
    NAV_WORLD(ctx, world);
    return agents_move(*w, moves);
}
ages_result AGES_CALL api_agents_stop(ages_plugin_ctx* ctx, ages_nav_world world, ages_cview agents)
{
    NAV_WORLD(ctx, world);
    return agents_stop(*w, agents);
}
ages_result AGES_CALL api_agents_finish_link(ages_plugin_ctx* ctx, ages_nav_world world, ages_nav_agent agent,
                                             uint32_t success)
{
    NAV_WORLD(ctx, world);
    return agents_finish_link(*w, agent, success);
}

// ---- frame -------------------------------------------------------------------------
ages_result AGES_CALL api_update_begin(ages_plugin_ctx* ctx, ages_nav_world world, const ages_nav_frame* frame,
                                       ages_cview states, uint32_t* out_job_count)
{
    NAV_WORLD(ctx, world);
    return update_begin(*w, ctx->space, frame, states, out_job_count);
}
ages_result AGES_CALL api_update_range(ages_plugin_ctx* ctx, ages_nav_world world, uint32_t begin, uint32_t end,
                                       uint32_t worker)
{
    NAV_WORLD(ctx, world);
    return update_range(*w, ctx->space, begin, end, worker);
}
ages_result AGES_CALL api_update_end(ages_plugin_ctx* ctx, ages_nav_world world, ages_view outputs, ages_view events,
                                     ages_nav_frame_result* out)
{
    NAV_WORLD(ctx, world);
    return update_end(*w, outputs, events, out);
}

ages_result AGES_CALL api_agent_read_path(ages_plugin_ctx* ctx, ages_nav_world world, ages_nav_agent agent,
                                          ages_view out, uint32_t* out_count)
{
    NAV_WORLD(ctx, world);
    if (!out_count || !view_ok<ages_nav_path_point>(out.data, out.count, out.stride)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    const Agent* a = w->agent(agent);
    if (!a) return AGES_ERR_INVALID_HANDLE;
    if (a->follow.status == AGES_NAV_STATUS_IDLE || a->follow.status == AGES_NAV_STATUS_WAITING) return AGES_OK;
    const uint32_t first = a->follow.segment, count = a->follow.point_count - first;
    *out_count = count;
    if (out.count < count) return AGES_ERR_BUFFER_TOO_SMALL;
    const ages_nav_path_point* path = w->path_of(agent.id);
    for (uint32_t i = 0; i < count; ++i) view_put(out, i, path[first + i]);
    return AGES_OK;
}

ages_result AGES_CALL api_agent_read_corridor(ages_plugin_ctx* ctx, ages_nav_world world, ages_nav_agent agent,
                                              ages_view out, uint32_t* out_count)
{
    NAV_WORLD(ctx, world);
    if (!out_count || !view_ok<ages_nav_corridor_slice>(out.data, out.count, out.stride)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    const Agent* a = w->agent(agent);
    if (!a) return AGES_ERR_INVALID_HANDLE;
    if (a->follow.status != AGES_NAV_STATUS_MOVING) return AGES_OK;
    const float detection =
        w->avoid[a->params.avoid_profile].detection_distance_m * ctx->space.units_per_meter;
    ages_nav_epic_edge edges[AGES_NAV_MAX_WALL_EDGES];
    const uint32_t edge_count = wall_edges(*w, ctx->space, 0, a->position, a->params.filter_slot, detection, edges,
                                           AGES_NAV_MAX_WALL_EDGES);
    ages_nav_corridor_slice slices[AGES_NAV_MAX_PATH_POINTS];
    const uint32_t first = a->follow.segment;
    const uint32_t count = corridor_build(ctx->space, w->path_of(agent.id) + first, a->follow.point_count - first,
                                          edges, edge_count, detection, slices, AGES_NAV_MAX_PATH_POINTS);
    *out_count = count;
    if (out.count < count) return AGES_ERR_BUFFER_TOO_SMALL;
    for (uint32_t i = 0; i < count; ++i) view_put(out, i, slices[i]);
    return AGES_OK;
}

#undef NAV_WORLD

const ages_nav_api kApi = {
    sizeof(ages_nav_api), AGES_NAV_API_MINOR,
    api_settings_default, api_avoid_params_default, api_agent_params_default, api_filter_default,
    api_world_create, api_world_destroy, api_world_get_info, api_world_set_filter, api_world_set_avoid_profile,
    api_asset_register, api_asset_unregister, world_add_asset_tiles, world_remove_tiles, world_cook,
    tiles_in_bounds, tiles_read, build_begin, build_range, build_end, build_cancel,
    query_paths, query_points, query_rays,
    api_link_add, api_link_remove, api_link_set_enabled,
    api_agent_add, api_agent_remove, api_agent_set_params, api_agents_move, api_agents_stop, api_agents_finish_link,
    api_update_begin, api_update_range, api_update_end,
    api_agent_read_path, api_agent_read_corridor, debug_snapshot, tile_read_mesh,
};

// ---- plugin -----------------------------------------------------------------------
ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host) || !host->space) return AGES_ERR_INVALID_ARG;
    const ages_space& space = *host->space;
    if (!(space.meters_per_unit > 0.0f) || !finite(space.meters_per_unit)) return AGES_ERR_INVALID_ARG;
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    BlobWriter b(ctx->host, "nav", AGES_NAV_STATE_SCHEMA);
    b.begin_chunk(kChunkWorlds, 1, AGES_CHUNK_REQUIRED);
    if (!ctx->worlds.save(b)) return AGES_ERR_OUT_OF_MEMORY;
    b.end_chunk();
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) {
        World& w = *ctx->world_data[ctx->worlds.index_at(i)];
        if (w.frame_open) return AGES_ERR_STATE;
        b.begin_chunk(kChunkWorld, 1, AGES_CHUNK_REQUIRED);
        b.put(w.desc);
        if (!save_world_chunk(w, b)) return AGES_ERR_OUT_OF_MEMORY;
        b.end_chunk();
        b.begin_chunk(kChunkAgents, 1, AGES_CHUNK_REQUIRED);
        if (!save_agents_chunk(w, b)) return AGES_ERR_OUT_OF_MEMORY;
        b.end_chunk();
        // Tiles (chunk NVTL) are the navmesh code's to add.
    }
    return b.finish(out);
}

ages_result load_all(ages_plugin_ctx* ctx, BlobReader& r)
{
    ages_state_chunk c;
    if (!r.next_chunk(&c) || c.tag != kChunkWorlds) return AGES_ERR_CORRUPT_DATA;
    ages_result res = ctx->worlds.load(r);
    if (res != AGES_OK) return res;
    if (!ctx->world_data.resize(ctx->worlds.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) {
        ages_nav_world_desc desc;
        if (!r.next_chunk(&c) || c.tag != kChunkWorld || r.get(&desc) != AGES_OK || check_desc(desc) != AGES_OK)
            return AGES_ERR_CORRUPT_DATA;
        World* w = ctx->host.create<World>();
        // Stored first, so that a failure below is cleaned up by clear_state.
        ctx->world_data[ctx->worlds.index_at(i)] = w;
        if (!w || !w->init(ctx->host, desc)) return AGES_ERR_OUT_OF_MEMORY;
        res = load_world_chunk(*w, r);
        if (res != AGES_OK) return res;
        if (!r.next_chunk(&c) || c.tag != kChunkAgents) return AGES_ERR_CORRUPT_DATA;
        res = load_agents_chunk(*w, r);
        if (res != AGES_OK) return res;
    }
    return AGES_OK;
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->worlds.size()) return AGES_ERR_STATE;
    BlobReader r;
    ages_result res = r.open(blob, blob_size, "nav");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_NAV_STATE_SCHEMA) return AGES_ERR_VERSION;
    ctx->clear_state();
    res = load_all(ctx, r);
    if (res != AGES_OK) ctx->clear_state();  // leave the context valid and empty
    return res;
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_worlds")) *out = AGES_NAV_MAX_WORLDS;
    else if (!strcmp(key, "max_agents")) *out = AGES_NAV_MAX_AGENTS;
    else if (!strcmp(key, "max_links")) *out = AGES_NAV_MAX_LINKS;
    else if (!strcmp(key, "max_path_points")) *out = AGES_NAV_MAX_PATH_POINTS;
    else if (!strcmp(key, "max_wall_edges")) *out = AGES_NAV_MAX_WALL_EDGES;
    else if (!strcmp(key, "max_filters")) *out = AGES_NAV_MAX_FILTERS;
    else if (!strcmp(key, "max_avoid_profiles")) *out = AGES_NAV_MAX_AVOID_PROFILES;
    else if (!strcmp(key, "max_areas")) *out = AGES_NAV_MAX_AREAS;
    else if (!strcmp(key, "max_events_per_agent")) *out = AGES_NAV_MAX_EVENTS_PER_AGENT;
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "nav", AGES_BUILD_ID, AGES_NAV_API_MAJOR, AGES_NAV_API_MINOR,
    AGES_NAV_STATE_SCHEMA, AGES_NAV_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace
}  // namespace nav
}  // namespace ages

AGES_PLUGIN_ENTRY(nav) { return host_abi_major == AGES_ABI_MAJOR ? &ages::nav::kDesc : nullptr; }
