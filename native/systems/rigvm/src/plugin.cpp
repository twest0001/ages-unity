// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Plugin descriptor and function table of ages_rigvm.
#include <string.h>

#include "context.hpp"

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID "rigvm 1.0"
#endif

namespace {

using namespace ages::rigvm;

#ifdef AGES_TEST_STATE_SCHEMA
constexpr uint32_t kDescSchema = AGES_TEST_STATE_SCHEMA;
#else
constexpr uint32_t kDescSchema = AGES_RIGVM_STATE_SCHEMA;
#endif

ages_result AGES_CALL cook_hierarchy(ages_plugin_ctx* ctx, const ages_rigvm_hierarchy_desc* desc,
                                     const ages_writer* out)
{
    return ctx ? hierarchy_cook(ctx->host, desc, out) : AGES_ERR_INVALID_ARG;
}

const ages_rigvm_api kApi = {
    sizeof(ages_rigvm_api), AGES_RIGVM_API_MINOR,
    asset_register, asset_unregister, asset_info,
    node_type_count, node_type_info, node_type_pin,
    cook_hierarchy, compile,
    program_info, program_variables, hierarchy_elements,
    instance_create, instance_destroy, instance_reset,
    set_variables, get_variables, set_controls, get_controls, set_debug,
    frame_begin, evaluate_range, frame_end,
    get_transforms, debug_nodes, debug_pin,
};

void AGES_CALL rigvm_shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    const ages::Host host = ctx->host;
    destroy_instances(ctx);
    host.destroy(ctx);  // the registry detaches and frees its assets
}

ages_result AGES_CALL rigvm_init(const ages_host_api* api, ages_plugin_ctx** out)
{
    if (!api || !out || !api->space) return AGES_ERR_INVALID_ARG;
    *out = nullptr;
    const ages::Host host(api);
    ages_plugin_ctx* ctx = host.create<ages_plugin_ctx>();
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    ctx->host = host;
    ctx->space = ages::anim::Space(*api->space);
    if (!ctx->space.valid()) host.logf(AGES_LOG_WARN, "rigvm", "invalid host space; assuming Z up, metres");
    ctx->pool.init(host);
    ctx->instances.init(host);
    ctx->nodes.init(host);
    ctx->node_ids.init(host);
    ages_result result = nodes_init(ctx);
    if (result == AGES_OK) result = assets_init(ctx);
    if (result != AGES_OK) {
        rigvm_shutdown(ctx);
        return result;
    }
    *out = ctx;
    return AGES_OK;
}

ages_result AGES_CALL rigvm_query(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (strcmp(key, "max_elements") == 0) *out = AGES_RIGVM_MAX_ELEMENTS;
    else if (strcmp(key, "max_nodes") == 0) *out = AGES_RIGVM_MAX_NODES;
    else if (strcmp(key, "max_slice") == 0) *out = AGES_RIGVM_MAX_SLICE;
    else if (strcmp(key, "instances") == 0) *out = ctx->pool.size();
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION,
    AGES_ABI_MAJOR, AGES_ABI_MINOR,
    AGES_RIGVM_SYSTEM_NAME, AGES_BUILD_ID,
    AGES_RIGVM_API_MAJOR, AGES_RIGVM_API_MINOR,
    kDescSchema, AGES_RIGVM_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DEBUG_SNAPSHOT,
    rigvm_init, rigvm_shutdown, state_save, state_load, rigvm_query,
    &kApi,
};

}  // namespace

AGES_PLUGIN_ENTRY(rigvm) { return host_abi_major == AGES_ABI_MAJOR ? &kDesc : nullptr; }
