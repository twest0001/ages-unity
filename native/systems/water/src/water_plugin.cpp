// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "water" plugin: context, function table and descriptor.
#include "water_internal.hpp"

ages_plugin_ctx::ages_plugin_ctx(::ages::Host h) : host(h), frame()
{
    worlds.init(host, AGES_WATER_MAX_WORLDS);
    wave_sets.init(host, AGES_WATER_MAX_WAVE_SETS);
    world_data.init(host);
    wave_data.init(host);
    terrains.init(host);
    hulls.init(host);
}

namespace ages {
namespace water {
namespace {

const ages_water_api kApi = {
    sizeof(ages_water_api), AGES_WATER_API_MINOR,
    default_world, default_wave_gen, default_body, default_buoyancy,
    world_create, world_destroy, world_set,
    waves_create_generated, waves_create_explicit, waves_destroy, waves_get,
    terrain_register, terrain_unregister, hull_register, hull_unregister,
    body_create, body_set, body_destroy, body_info,
    exclusion_set, query,
    floater_create, floater_set, floater_destroy,
    step_begin, step_range, step_end,
    surface_build, surface_select, gpu_data, info_bake_range, debug_snapshot,
};

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host) || !host->space) return AGES_ERR_INVALID_ARG;
    const ages_space& space = *host->space;
    if (!finite(space.meters_per_unit) || !(space.meters_per_unit > 0.0f) || !finite(space.up) ||
        !finite(space.forward) || !finite(space.right))
        return AGES_ERR_INVALID_ARG;
    ages_plugin_ctx* ctx = Host(host).create<ages_plugin_ctx>(Host(host));
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    ctx->frame.up = space.up;
    ctx->frame.forward = space.forward;
    ctx->frame.right = space.right;
    ctx->frame.units_per_meter = 1.0f / space.meters_per_unit;
    *out = ctx;
    return AGES_OK;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    state_clear(ctx);
    release_assets(ctx);
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_worlds")) *out = AGES_WATER_MAX_WORLDS;
    else if (!strcmp(key, "max_bodies")) *out = AGES_WATER_MAX_BODIES;
    else if (!strcmp(key, "max_floaters")) *out = AGES_WATER_MAX_FLOATERS;
    else if (!strcmp(key, "max_pontoons")) *out = AGES_WATER_MAX_PONTOONS;
    else if (!strcmp(key, "max_waves")) *out = AGES_WATER_MAX_WAVES;
    else if (!strcmp(key, "max_wave_sets")) *out = AGES_WATER_MAX_WAVE_SETS;
    else if (!strcmp(key, "max_hulls")) *out = AGES_WATER_MAX_HULLS;
    else if (!strcmp(key, "max_terrains")) *out = AGES_WATER_MAX_TERRAINS;
    else if (!strcmp(key, "gpu_layout"))
        *out = int64_t(sizeof(ages_water_gpu_wave) | (sizeof(ages_water_gpu_body) << 16));
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "water", AGES_BUILD_ID, AGES_WATER_API_MAJOR, AGES_WATER_API_MINOR,
    AGES_WATER_STATE_SCHEMA, AGES_WATER_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC | AGES_CAP_DEBUG_SNAPSHOT,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

} // namespace
} // namespace water
} // namespace ages

AGES_PLUGIN_ENTRY(water) { return host_abi_major == AGES_ABI_MAJOR ? &ages::water::kDesc : nullptr; }
