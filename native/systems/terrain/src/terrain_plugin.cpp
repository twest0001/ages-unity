// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The ages_terrain plugin: context, function table and descriptor.
#include "terrain_core.hpp"

#include <string.h>

namespace ages::terrain {
namespace {

const ages_terrain_api kApi = {
    sizeof(ages_terrain_api), AGES_TERRAIN_API_MINOR,
    a_default_terrain_desc, b_default_grass_variety, b_default_foliage_type, b_default_foliage_sim,
    a_asset_register, a_asset_unregister,
    a_terrain_create, a_terrain_destroy, a_terrain_info, a_set_origin, a_set_lod_settings, a_set_layers, a_component_bounds,
    a_view_create, a_view_destroy,
    a_lod_range, a_build_draw_list, a_texels_range,
    a_collision_info, a_collision_range, a_sample_range, a_raycast_range,
    a_edit_apply, a_region_read, a_region_write, a_revert,
    b_grass_set_varieties, b_grass_set_exclusions, b_grass_info, b_grass_update, b_grass_build_range,
    b_foliage_simulate, b_foliage_place,
    b_foliage_set_create, b_foliage_set_destroy, b_foliage_add, b_foliage_remove, b_foliage_remove_radius,
    b_foliage_set_info, b_foliage_get, b_foliage_cull_range,
};

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    const Host host = ctx->host;
    if (ctx->core) {
        for (uint32_t i = 0; i < AGES_TERRAIN_MAX_TERRAINS; ++i) destroy_instance(ctx, i);
        vegetation_shutdown(ctx);
        for (uint32_t i = 0; i < AGES_TERRAIN_MAX_ASSETS; ++i) host.destroy(ctx->core->assets[i]);
        host.destroy(ctx->core);
    }
    host.destroy(ctx);
}

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host) || !host->space) return AGES_ERR_INVALID_ARG;
    const float mpu = host->space->meters_per_unit;
    if (!(mpu > 0.0f) || !finite_f(mpu)) return AGES_ERR_INVALID_ARG;
    *out = nullptr;
    ages_plugin_ctx* ctx = Host(host).create<ages_plugin_ctx>(host);
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    ctx->core = ctx->host.create<CoreState>();
    if (!ctx->core) {
        shutdown(ctx);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->core->view_ids.init(ctx->host, kMaxViewSlots);
    *out = ctx;
    return AGES_OK;
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_assets")) *out = AGES_TERRAIN_MAX_ASSETS;
    else if (!strcmp(key, "max_terrains")) *out = AGES_TERRAIN_MAX_TERRAINS;
    else if (!strcmp(key, "max_views")) *out = AGES_TERRAIN_MAX_VIEWS;
    else if (!strcmp(key, "max_layers")) *out = AGES_TERRAIN_MAX_LAYERS;
    else if (!strcmp(key, "max_atlas_side")) *out = AGES_TERRAIN_MAX_ATLAS_SIDE;
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "terrain", AGES_BUILD_ID,
    AGES_TERRAIN_API_MAJOR, AGES_TERRAIN_API_MINOR,
    AGES_TERRAIN_STATE_SCHEMA, AGES_TERRAIN_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC | AGES_CAP_HOST_PARALLEL,
    init, shutdown, state_save, state_load, query_key,
    &kApi,
};

} // namespace
} // namespace ages::terrain

AGES_PLUGIN_ENTRY(terrain) { return host_abi_major == AGES_ABI_MAJOR ? &ages::terrain::kDesc : nullptr; }
