// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Plugin entry point, context lifetime and queries.
#include "context.hpp"

#include <string.h>

namespace ages {
namespace flesh {

AssetEntry* find_asset(const ages_plugin_ctx* ctx, uint64_t id)
{
    for (AssetEntry* entry : ctx->assets)
        if (entry->id == id) return entry;
    return nullptr;
}

Instance* find_instance(const ages_plugin_ctx* ctx, uint64_t id)
{
    if (!ctx->pool.valid(id)) return nullptr;
    const uint32_t index = HandlePool::index(id);
    return index < ctx->instances.size() ? ctx->instances[index] : nullptr;
}

Instance* new_instance(Host host) { return host.create<Instance>(); }

void clear_instances(ages_plugin_ctx* ctx)
{
    for (Instance*& instance : ctx->instances) {
        ctx->host.destroy(instance);
        instance = nullptr;
    }
    ctx->instances.clear();
    ctx->pool.clear();
    for (AssetEntry* entry : ctx->assets) entry->users = 0;
}

void free_asset(Host host, AssetEntry* entry)
{
    if (!entry) return;
    host.free(entry->owned);
    host.destroy(entry);
}

namespace {

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || !host->mem_alloc || !host->mem_free || !host->space ||
        !(host->space->meters_per_unit > 0.0f))
        return AGES_ERR_INVALID_ARG;
    const Host h(host);
    *out = h.create<ages_plugin_ctx>(h);
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    const Host host = ctx->host;
    clear_instances(ctx);
    for (AssetEntry* entry : ctx->assets) free_asset(host, entry);
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_instances")) *out = AGES_FLESH_MAX_INSTANCES;
    else if (!strcmp(key, "max_vertices")) *out = AGES_FLESH_MAX_VERTICES;
    else if (!strcmp(key, "max_tets")) *out = AGES_FLESH_MAX_TETS;
    else if (!strcmp(key, "max_colliders")) *out = AGES_FLESH_MAX_COLLIDERS;
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "flesh", AGES_BUILD_ID, AGES_FLESH_API_MAJOR, AGES_FLESH_API_MINOR,
    AGES_FLESH_STATE_SCHEMA, AGES_FLESH_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC | AGES_CAP_DEBUG_SNAPSHOT |
        AGES_CAP_HOST_PARALLEL,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

} // namespace
} // namespace flesh
} // namespace ages

AGES_PLUGIN_ENTRY(flesh) { return host_abi_major == AGES_ABI_MAJOR ? &ages::flesh::kDesc : nullptr; }
