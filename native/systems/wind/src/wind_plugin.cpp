// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The "wind" plugin: descriptor, function table, defaults and the asset
// registry. Worlds are in wind_world.cpp, the state blob in wind_state.cpp.
#include "wind_internal.hpp"

#include "ages/core/blob.hpp"
#include "wind_split.hpp"

namespace ages {
namespace wind {

Asset* find_asset(ages_plugin_ctx* ctx, uint64_t asset_id)
{
    for (uint32_t i = 0; i < ctx->assets.size(); ++i)
        if (ctx->assets[i].id == asset_id) return &ctx->assets[i];
    return nullptr;
}

namespace {

template <class T>
ages_result check_out(const T* out)
{
    if (!out || out->size < sizeof(T)) return AGES_ERR_INVALID_ARG;
    return out->version == AGES_WIND_STRUCT_VERSION ? AGES_OK : AGES_ERR_VERSION;
}

#define AGES_WIND_CHECK(out)                  \
    if (!ctx) return AGES_ERR_INVALID_ARG;    \
    const ages_result checked = check_out(out); \
    if (checked != AGES_OK) return checked

ages_result AGES_CALL default_tuning(ages_plugin_ctx* ctx, ages_wind_tuning* out)
{
    AGES_WIND_CHECK(out);
    sim::default_tuning(out);
    return AGES_OK;
}

ages_result AGES_CALL default_wind(ages_plugin_ctx* ctx, ages_wind_params* out)
{
    AGES_WIND_CHECK(out);
    sim::default_wind(ctx->host.space(), out);
    return AGES_OK;
}

ages_result AGES_CALL default_source(ages_plugin_ctx* ctx, uint32_t type, ages_wind_source_desc* out)
{
    AGES_WIND_CHECK(out);
    if (type > AGES_WIND_SOURCE_POINT) return AGES_ERR_INVALID_ARG;
    sim::default_source(ctx->host.space(), type, out);
    return AGES_OK;
}

ages_result AGES_CALL default_force(ages_plugin_ctx* ctx, uint32_t basis, ages_wind_force_desc* out)
{
    AGES_WIND_CHECK(out);
    if (basis > AGES_WIND_FORCE_CONE) return AGES_ERR_INVALID_ARG;
    sim::default_force(ctx->host.space(), basis, out);
    return AGES_OK;
}

ages_result AGES_CALL default_event(ages_plugin_ctx* ctx, uint32_t type, ages_wind_event_desc* out)
{
    AGES_WIND_CHECK(out);
    if (type > AGES_WIND_EVENT_BURST) return AGES_ERR_INVALID_ARG;
    sim::default_event(type, out);
    return AGES_OK;
}

ages_result AGES_CALL default_capsule(ages_plugin_ctx* ctx, ages_wind_capsule_desc* out)
{
    AGES_WIND_CHECK(out);
    sim::default_capsule(ctx->host.space(), out);
    return AGES_OK;
}

ages_result AGES_CALL default_group(ages_plugin_ctx* ctx, uint32_t flags, ages_wind_group* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    sim::default_group(flags, out);
    return AGES_OK;
}

ages_result AGES_CALL default_foliage_type(ages_plugin_ctx* ctx, ages_wind_foliage_type* out)
{
    AGES_WIND_CHECK(out);
    fill_default_foliage_type(ctx->host.space(), out);
    return AGES_OK;
}

ages_result AGES_CALL default_bake_input(ages_plugin_ctx* ctx, ages_wind_bake_input* out)
{
    AGES_WIND_CHECK(out);
    fill_default_bake_input(out);
    return AGES_OK;
}

ages_result AGES_CALL bake_skeleton_fn(ages_plugin_ctx* ctx, const ages_wind_bake_input* input, const ages_writer* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return bake_skeleton(*ctx->host.api(), input, out);
}

ages_result AGES_CALL asset_register(ages_plugin_ctx* ctx, uint64_t asset_id, const void* data, uint64_t size)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result valid = asset_validate(data, size);
    if (valid != AGES_OK) return valid;
    Asset* existing = find_asset(ctx, asset_id);
    if (existing && existing->users) return AGES_ERR_STATE;
    if (!existing && ctx->assets.size() >= AGES_WIND_MAX_ASSETS) return AGES_WIND_ERR_LIMIT;

    Asset asset = {};
    asset.id = asset_id;
    memcpy(&asset.header, data, sizeof(AssetHeader));
    asset.bones = ctx->host.alloc<AssetBone>(asset.header.bone_count, AGES_MEM_STATE);
    if (!asset.bones) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(asset.bones, static_cast<const uint8_t*>(data) + sizeof(AssetHeader),
           size_t(asset.header.bone_count) * sizeof(AssetBone));
    if (existing) {
        ctx->host.free(existing->bones);
        *existing = asset;
    } else if (!ctx->assets.push(asset)) {
        ctx->host.free(asset.bones);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result AGES_CALL asset_unregister(ages_plugin_ctx* ctx, uint64_t asset_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Asset* asset = find_asset(ctx, asset_id);
    if (!asset) return AGES_ERR_NOT_FOUND;
    if (asset->users) return AGES_ERR_STATE;
    ctx->host.free(asset->bones);
    ctx->assets.remove_at(static_cast<uint32_t>(asset - ctx->assets.data()));
    return AGES_OK;
}

ages_result AGES_CALL asset_info(ages_plugin_ctx* ctx, uint64_t asset_id, ages_wind_asset_info* out)
{
    AGES_WIND_CHECK(out);
    const Asset* asset = find_asset(ctx, asset_id);
    if (!asset) return AGES_ERR_NOT_FOUND;
    out->bone_count = asset->header.bone_count;
    out->group_count = asset->header.group_count;
    out->height_m = asset->header.height_m;
    out->bounds_radius_m = asset->header.bounds_radius_m;
    out->mass_kg = asset->header.mass_kg;
    out->drag_area_m2 = asset->header.drag_area_m2;
    return AGES_OK;
}

ages_result AGES_CALL foliage_simulate_fn(ages_plugin_ctx* ctx, const ages_wind_foliage_type* types,
                                          uint32_t type_count, const ages_wind_tile_desc* tile,
                                          const ages_wind_foliage_instance* blockers, uint32_t blocker_count,
                                          ages_wind_foliage_instance* out, uint32_t capacity, uint32_t* out_count)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return foliage_simulate(*ctx->host.api(), types, type_count, tile, blockers, blocker_count, out, capacity,
                            out_count);
}

ages_result AGES_CALL foliage_place_fn(ages_plugin_ctx* ctx, const ages_wind_foliage_type* types, uint32_t type_count,
                                       const ages_wind_tile_desc* tile, const ages_wind_foliage_instance* instances,
                                       const ages_wind_ground_hit* hits, uint32_t count,
                                       ages_transform* out_transforms, uint32_t* out_source, uint32_t* out_count)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return foliage_place(*ctx->host.api(), types, type_count, tile, instances, hits, count, out_transforms,
                         out_source, out_count);
}

ages_wind_api make_api()
{
    ages_wind_api api = {};
    api.size = sizeof(ages_wind_api);
    api.version = AGES_WIND_API_MINOR;
    api.default_tuning = default_tuning;
    api.default_wind = default_wind;
    api.default_source = default_source;
    api.default_force = default_force;
    api.default_event = default_event;
    api.default_capsule = default_capsule;
    api.default_group = default_group;
    api.default_foliage_type = default_foliage_type;
    api.default_bake_input = default_bake_input;
    api.bake_skeleton = bake_skeleton_fn;
    api.asset_register = asset_register;
    api.asset_unregister = asset_unregister;
    api.asset_info = asset_info;
    api.foliage_simulate = foliage_simulate_fn;
    api.foliage_place = foliage_place_fn;
    fill_world_api(&api);
    return api;
}

// ---- plugin -------------------------------------------------------------------

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host) || !host->space) return AGES_ERR_INVALID_ARG;
    if (!(host->space->meters_per_unit > 0.0f) || !finite(host->space->meters_per_unit)) return AGES_ERR_INVALID_ARG;
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    destroy_all_worlds(ctx);
    for (uint32_t i = 0; i < ctx->assets.size(); ++i) ctx->host.free(ctx->assets[i].bones);
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_worlds")) *out = AGES_WIND_MAX_WORLDS;
    else if (!strcmp(key, "max_species")) *out = AGES_WIND_MAX_SPECIES;
    else if (!strcmp(key, "max_bones")) *out = AGES_WIND_MAX_BONES;
    else if (!strcmp(key, "max_instances")) *out = AGES_WIND_MAX_INSTANCES;
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

// Filled by the entry point: a call here would be a static constructor, which
// blocks unloading.
ages_wind_api kApi;

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "wind", AGES_BUILD_ID, AGES_WIND_API_MAJOR, AGES_WIND_API_MINOR,
    AGES_WIND_STATE_SCHEMA, AGES_WIND_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace
}  // namespace wind
}  // namespace ages

AGES_PLUGIN_ENTRY(wind) {
    if (host_abi_major != AGES_ABI_MAJOR) return nullptr;
    ages::wind::kApi = ages::wind::make_api();
    return &ages::wind::kDesc;
}
