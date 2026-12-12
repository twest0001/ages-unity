// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "materials" plugin: descriptor, function table, init and queries.
#include "materials_internal.hpp"

namespace ages {
namespace materials {
namespace {

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host) || !host->space) return AGES_ERR_INVALID_ARG;
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_entries")) *out = AGES_MAT_MAX_ENTRIES;
    else if (!strcmp(key, "max_slabs")) *out = AGES_MAT_MAX_SLABS;
    else if (!strcmp(key, "max_closures")) *out = AGES_MAT_MAX_CLOSURES;
    else if (!strcmp(key, "max_textures")) *out = AGES_MAT_MAX_TEXTURES;
    else if (!strcmp(key, "max_depth")) *out = AGES_MAT_MAX_DEPTH;
    else if (!strcmp(key, "gpu_layout")) *out = sizeof(ages_mat_gpu_slab);
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

const ages_materials_api kApi = {
    sizeof(ages_materials_api),
    AGES_MAT_API_MINOR,
    layer_set,
    layer_remove,
    blend_set,
    blend_remove,
    material_set,
    material_remove,
    material_compile,
    instance_create,
    instance_clone,
    instance_destroy,
    instance_reset,
    instance_set_params,
    set_params_batch,
    instance_set_textures,
    instance_set_layer,
    take_dirty,
    instance_info,
    instance_write_params,
    instance_textures,
    topology_hlsl,
    stats,
};

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "materials", AGES_BUILD_ID, AGES_MAT_API_MAJOR, AGES_MAT_API_MINOR,
    AGES_MAT_STATE_SCHEMA, AGES_MAT_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_DETERMINISTIC,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace
}  // namespace materials
}  // namespace ages

AGES_PLUGIN_ENTRY(materials)
{
    return host_abi_major == AGES_ABI_MAJOR ? &ages::materials::kDesc : nullptr;
}
