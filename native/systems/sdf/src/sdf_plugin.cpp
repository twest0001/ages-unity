// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The ages_sdf plugin: descriptor, function table, lifetime.
#include <string.h>

#include "sdf_core.hpp"

namespace ages::sdf {
namespace {

const ages_sdf_api kApi = {
    sizeof(ages_sdf_api), AGES_SDF_API_MINOR,
    default_bake_settings, default_view_desc,
    bake_begin, bake_info, bake_run, bake_finish, bake_read, bake_destroy,
    scene_create, scene_destroy,
    mesh_register, mesh_release, mesh_info,
    instances_create, instances_destroy, instances_update, scene_commit,
    query_distance, query_rays,
    view_create, view_destroy, view_resources, view_invalidate, view_prepare, view_write, view_stats,
};

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host) || !host->space) return AGES_ERR_INVALID_ARG;
    const float mpu = host->space->meters_per_unit;
    if (!(mpu > 0.0f) || !finite(mpu)) return AGES_ERR_INVALID_ARG;
    ages_plugin_ctx* ctx = Host(host).create<ages_plugin_ctx>();
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    ctx->host = Host(host);
    ctx->scenes.init(ctx->host, AGES_SDF_MAX_SCENES);
    ctx->mesh_slots.init(ctx->host);
    ctx->free_mesh_slots.init(ctx->host);
    ctx->mesh_ids.init(ctx->host);
    *out = ctx;
    return AGES_OK;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    for (uint32_t i = 0; i < AGES_SDF_MAX_BAKES; ++i) bake_free(*ctx, i);
    for (uint32_t i = 0; i < AGES_SDF_MAX_SCENES; ++i) scene_free(*ctx, ctx->scene_slots[i]);
    meshes_free(*ctx);
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_scenes")) *out = AGES_SDF_MAX_SCENES;
    else if (!strcmp(key, "max_views")) *out = AGES_SDF_MAX_VIEWS;
    else if (!strcmp(key, "max_bakes")) *out = AGES_SDF_MAX_BAKES;
    else if (!strcmp(key, "max_meshes")) *out = AGES_SDF_MAX_MESHES;
    else if (!strcmp(key, "max_instances")) *out = AGES_SDF_MAX_INSTANCES;
    else if (!strcmp(key, "max_triangles")) *out = AGES_SDF_MAX_TRIANGLES;
    else if (!strcmp(key, "gpu_layout")) *out = sizeof(ages_sdf_gpu_constants);
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "sdf", AGES_BUILD_ID, AGES_SDF_API_MAJOR, AGES_SDF_API_MINOR,
    AGES_SDF_STATE_SCHEMA, AGES_SDF_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace
}  // namespace ages::sdf

AGES_PLUGIN_ENTRY(sdf) { return host_abi_major == AGES_ABI_MAJOR ? &ages::sdf::kDesc : nullptr; }
