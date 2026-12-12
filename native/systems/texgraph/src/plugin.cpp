// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "texgraph" plugin: descriptor, function table and the catalogue queries.
#include "tg_internal.hpp"

namespace ages {
namespace tg {
namespace {

ages_result AGES_CALL op_count(ages_plugin_ctx* ctx, uint32_t* out_count)
{
    if (!ctx || !out_count) return AGES_ERR_INVALID_ARG;
    *out_count = OP_COUNT;
    return AGES_OK;
}

ages_result AGES_CALL op_info(ages_plugin_ctx* ctx, uint32_t op_index, ages_tg_op_info* out)
{
    return ctx ? catalog_op_info(ctx->catalog, op_index, out) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL op_pin(ages_plugin_ctx* ctx, uint32_t op_index, uint32_t pin, ages_tg_pin_info* out)
{
    return ctx ? catalog_pin_info(ctx->catalog, op_index, pin, out) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL enum_entries(ages_plugin_ctx* ctx, uint32_t enum_id, uint32_t first, uint32_t count,
                                   ages_tg_enum_entry* out, uint32_t* out_total)
{
    return ctx ? catalog_enum_entries(enum_id, first, count, out, out_total) : AGES_ERR_INVALID_ARG;
}

const ages_tg_api kApi = {
    sizeof(ages_tg_api), AGES_TG_API_MINOR,
    op_count, op_info, op_pin, enum_entries,
    graph_diagnose, graph_register, graph_unregister, graph_info, graph_params, graph_outputs,
    image_register, image_unregister,
    instance_create, instance_destroy, instance_set_params, instance_set_size, instance_info, instance_params,
    plan_begin, plan_resource_ops, plan_passes, plan_data, plan_outputs, plan_commit, plan_end,
    cache_set_budget, cache_info, cache_invalidate,
};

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
    for (Instance* inst : ctx->instance_data) host.destroy(inst);
    for (Graph* g : ctx->graphs) free_graph(host, g);
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_graphs")) *out = AGES_TG_MAX_GRAPHS;
    else if (!strcmp(key, "max_instances")) *out = AGES_TG_MAX_INSTANCES;
    else if (!strcmp(key, "max_nodes")) *out = AGES_TG_MAX_NODES;
    else if (!strcmp(key, "default_budget_bytes")) *out = int64_t(AGES_TG_DEFAULT_BUDGET_BYTES);
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "texgraph", AGES_BUILD_ID, AGES_TG_API_MAJOR, AGES_TG_API_MINOR,
    AGES_TG_STATE_SCHEMA, AGES_TG_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_DETERMINISTIC,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace
}  // namespace tg
}  // namespace ages

AGES_PLUGIN_ENTRY(texgraph) { return host_abi_major == AGES_ABI_MAJOR ? &ages::tg::kDesc : nullptr; }
