// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "vt" plugin: descriptor, init and shutdown.
#include "vt_internal.hpp"

namespace ages {
namespace vt {
namespace {

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host)) return AGES_ERR_INVALID_ARG;
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    const Host host = ctx->host;
    for (uint32_t i = 0; i < AGES_VT_MAX_CONTEXTS; ++i) {
        if (!ctx->contexts[i]) continue;
        release_context(host, ctx->contexts[i]);
        host.destroy(ctx->contexts[i]);
    }
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_contexts")) *out = AGES_VT_MAX_CONTEXTS;
    else if (!strcmp(key, "max_textures")) *out = AGES_VT_MAX_TEXTURES;
    else if (!strcmp(key, "max_pools")) *out = AGES_VT_MAX_POOLS;
    else if (!strcmp(key, "gpu_layout")) *out = sizeof(ages_vt_gpu_texture);
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "vt", AGES_BUILD_ID, AGES_VT_API_MAJOR, AGES_VT_API_MINOR,
    AGES_VT_STATE_SCHEMA, AGES_VT_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_DETERMINISTIC,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace
}  // namespace vt
}  // namespace ages

AGES_PLUGIN_ENTRY(vt) { return host_abi_major == AGES_ABI_MAJOR ? &ages::vt::kDesc : nullptr; }
