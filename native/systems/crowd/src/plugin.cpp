// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The "crowd" library: descriptor, context, agent types and the function table.
// Ported algorithms live in epic/ (see docs/SOURCES.md).

#include <stddef.h>
#include <string.h>

#include "crowd_core.h"

namespace {

using ages::Host;
namespace crowd = ages::crowd;

ages_result AGES_CALL default_agent_type(ages_plugin_ctx* ctx, ages_crowd_agent_type* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    crowd::sim_default_agent_type(ctx->host.space(), out);
    return AGES_OK;
}

ages_result AGES_CALL default_lod_params(ages_plugin_ctx* ctx, ages_crowd_lod_params* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    crowd::sim_default_lod_params(ctx->host.space(), out);
    return AGES_OK;
}

ages_result AGES_CALL agent_type_register(ages_plugin_ctx* ctx, uint64_t type_id, const ages_crowd_agent_type* type)
{
    if (!ctx || !type || type->size < sizeof(*type) || !crowd::sim_agent_type_valid(*type)) return AGES_ERR_INVALID_ARG;
    int32_t at = crowd::find_type(ctx, type_id);
    if (at < 0) {
        for (uint32_t i = 0; i < ctx->types.size() && at < 0; ++i)
            if (!ctx->types[i].live) at = int32_t(i);
        if (at < 0) {
            if (!ctx->types.resize(ctx->types.size() + 1)) return AGES_ERR_OUT_OF_MEMORY;
            at = int32_t(ctx->types.size() - 1);
        }
        ctx->types[uint32_t(at)].users = 0;
    }
    crowd::AgentType& t = ctx->types[uint32_t(at)];
    t.id = type_id;
    t.live = 1;
    t.desc = *type;
    t.desc.size = sizeof(t.desc);
    t.desc.version = AGES_CROWD_AGENT_TYPE_VERSION;
    return AGES_OK;
}

ages_result AGES_CALL agent_type_unregister(ages_plugin_ctx* ctx, uint64_t type_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const int32_t at = crowd::find_type(ctx, type_id);
    if (at < 0) return AGES_ERR_NOT_FOUND;
    if (ctx->types[uint32_t(at)].users != 0) return AGES_ERR_STATE;
    ctx->types[uint32_t(at)].live = 0;
    return AGES_OK;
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
    crowd::clear_worlds(ctx);
    for (uint32_t i = 0; i < ctx->graphs.size(); ++i) ctx->host.destroy(ctx->graphs[i]);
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
        { "max_worlds", AGES_CROWD_MAX_WORLDS },
        { "max_agents", AGES_CROWD_MAX_AGENTS },
        { "max_lanes", AGES_CROWD_MAX_LANES },
        { "max_obstacles", AGES_CROWD_MAX_OBSTACLES },
        { "max_viewers", AGES_CROWD_MAX_VIEWERS },
    };
    for (const auto& l : kLimits) {
        if (strcmp(l.key, key) == 0) {
            *out = l.value;
            return AGES_OK;
        }
    }
    return AGES_ERR_NOT_FOUND;
}

namespace api = ages::crowd::api;

const ages_crowd_api kApi = {
    sizeof(ages_crowd_api), AGES_CROWD_API_MINOR,
    default_agent_type, default_lod_params,
    api::graph_build, api::graph_register, api::graph_unregister, api::graph_info,
    api::find_nearest_lanes, api::lane_locations, api::lane_info, api::lane_links, api::lane_points, api::find_path,
    agent_type_register, agent_type_unregister,
    api::world_create, api::world_destroy, api::world_set_lod_params,
    api::agents_create, api::agents_destroy, api::agents_set_goal, api::agents_teleport, api::agents_get,
    api::obstacles_set, api::lanes_set_open, api::disturbance_add,
    api::step, api::step_begin, api::lod_range, api::lod_commit, api::follow_range, api::steer_range,
    api::move_range, api::step_end,
    api::write_poses_range, api::events_drain, api::world_stats, api::lane_occupancy, api::agent_debug,
};

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "crowd", AGES_BUILD_ID, AGES_CROWD_API_MAJOR, AGES_CROWD_API_MINOR,
    AGES_CROWD_STATE_SCHEMA, AGES_CROWD_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC | AGES_CAP_DEBUG_SNAPSHOT,
    init, shutdown, crowd::state_save, crowd::state_load, query_key, &kApi,
};

}  // namespace

AGES_PLUGIN_ENTRY(crowd) { return host_abi_major == AGES_ABI_MAJOR ? &kDesc : nullptr; }
