// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "custom" plugin: descriptor, init, shutdown and query.
#include "custom_internal.hpp"

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID "dev"
#endif

namespace ages {
namespace custom {
namespace {

// portcore allocates through one host per image (one context per loaded image).
bool g_has_context = false;

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    // The first host API version ends where `flags` begins.
    if (!host || !out || host->size < __builtin_offsetof(ages_host_api, flags)) return AGES_ERR_INVALID_ARG;
    *out = nullptr;
    if (g_has_context) return AGES_ERR_STATE;
    ages::portcore::set_host(host);
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    if (!*out) {
        ages::portcore::set_host(nullptr);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    g_has_context = true;
    return AGES_OK;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    clear_state(ctx, false);
    const Host host = ctx->host;
    host.destroy(ctx);
    ages::portcore::set_host(nullptr);
    g_has_context = false;
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_params")) *out = AGES_CUSTOM_MAX_PARAMS;
    else if (!strcmp(key, "max_states")) *out = AGES_CUSTOM_MAX_STATES;
    else if (!strcmp(key, "max_uvs")) *out = AGES_CUSTOM_MAX_UVS;
    else if (!strcmp(key, "max_influences")) *out = AGES_CUSTOM_MAX_INFLUENCES;
    else if (!strcmp(key, "max_image_size")) *out = AGES_CUSTOM_MAX_IMAGE_SIZE;
    else if (!strcmp(key, "max_lods")) *out = AGES_CUSTOM_MAX_LODS;
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

// AGES_CAP_DETERMINISTIC is not claimed until it is tested across both builds.
const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "custom", AGES_BUILD_ID, AGES_CUSTOM_API_MAJOR, AGES_CUSTOM_API_MINOR,
    AGES_CUSTOM_STATE_SCHEMA, AGES_CUSTOM_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace
}  // namespace custom
}  // namespace ages

AGES_PLUGIN_ENTRY(custom) { return host_abi_major == AGES_ABI_MAJOR ? &ages::custom::kDesc : nullptr; }
