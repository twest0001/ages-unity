// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The vfx plugin: descriptor, lifetime, limits and the function table.
#include "vfx_internal.hpp"

namespace ages {
namespace vfx {
namespace {

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out_ctx)
{
    if (!host || !out_ctx || !host->mem_alloc || !host->mem_free || !host->space) return AGES_ERR_INVALID_ARG;
    const Host h(host);
    ages_plugin_ctx* ctx = h.create<ages_plugin_ctx>(h);
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    *out_ctx = ctx;
    return AGES_OK;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    destroy_worlds(ctx);
    destroy_effects(ctx);
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_effects")) *out = AGES_VFX_MAX_EFFECTS;
    else if (!strcmp(key, "max_worlds")) *out = AGES_VFX_MAX_WORLDS;
    else if (!strcmp(key, "max_instances")) *out = AGES_VFX_MAX_INSTANCES;
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

const ages_vfx_api kApi = {
    sizeof(ages_vfx_api), AGES_VFX_API_MINOR,
    effect_register, effect_unregister, effect_info,
    world_create, world_destroy, world_info,
    instance_create, instance_destroy, instances_update, instance_play, instance_info,
    world_step, world_batches,
    batch_simulate,
};

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "vfx", AGES_BUILD_ID, AGES_VFX_API_MAJOR, AGES_VFX_API_MINOR,
    AGES_VFX_STATE_SCHEMA, AGES_VFX_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace
}  // namespace vfx
}  // namespace ages

AGES_PLUGIN_ENTRY(vfx) { return host_abi_major == AGES_ABI_MAJOR ? &ages::vfx::kDesc : nullptr; }
