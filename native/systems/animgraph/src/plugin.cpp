// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Library entry point: context lifetime, state, queries and the function table.
// Every function forwards to the core (ages/animgraph/core.hpp).
#include "ages/ages_plugin.h"
#include "ages/animgraph/core.hpp"

struct ages_plugin_ctx {
    ages::Host host;
    ages::animgraph::Context* core;
};

namespace ages {
namespace animgraph {
namespace {

ages_result AGES_CALL plugin_init(const ages_host_api* api, ages_plugin_ctx** out)
{
    if (!api || !out || !api->space) return AGES_ERR_INVALID_ARG;
    *out = nullptr;
    const Host host(api);
    ages_plugin_ctx* ctx = host.create<ages_plugin_ctx>();
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    ctx->host = host;
    ctx->core = context_create(host);
    if (!ctx->core) {
        host.destroy(ctx);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    *out = ctx;
    return AGES_OK;
}

void AGES_CALL plugin_shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    const Host host = ctx->host;
    context_destroy(ctx->core);
    host.destroy(ctx);
}

ages_result AGES_CALL plugin_state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    return state_save(*ctx->core, out);
}

// The host re-registers every asset before this call.
ages_result AGES_CALL plugin_state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    return state_load(*ctx->core, blob, size);
}

ages_result AGES_CALL plugin_query(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    return AGES_ERR_NOT_FOUND;
}

#define AGES_FORWARD(call) return ctx ? call : AGES_ERR_INVALID_ARG

ages_result AGES_CALL api_asset_register(ages_plugin_ctx* ctx, ages_asset_id id, const void* blob, uint64_t size,
                                         uint32_t flags)
{
    AGES_FORWARD(asset_register(*ctx->core, id, blob, size, flags));
}
ages_result AGES_CALL api_asset_unregister(ages_plugin_ctx* ctx, ages_asset_id id)
{
    AGES_FORWARD(asset_unregister(*ctx->core, id));
}
ages_result AGES_CALL api_asset_info(ages_plugin_ctx* ctx, ages_asset_id id, ages_asset_info* out)
{
    AGES_FORWARD(asset_info(*ctx->core, id, out));
}
ages_result AGES_CALL api_blend_profile_cook(ages_plugin_ctx* ctx, ages_asset_id skeleton,
                                             const ages_blend_profile_desc* desc, const ages_writer* out)
{
    AGES_FORWARD(blend_profile_cook_entry(*ctx->core, skeleton, desc, out));
}
ages_result AGES_CALL api_blend_space_cook(ages_plugin_ctx* ctx, ages_asset_id skeleton,
                                           const ages_blend_space_desc* desc, const ages_writer* out)
{
    AGES_FORWARD(blend_space_cook_entry(*ctx->core, skeleton, desc, out));
}
ages_result AGES_CALL api_montage_cook(ages_plugin_ctx* ctx, ages_asset_id skeleton, const ages_montage_desc* desc,
                                       const ages_writer* out)
{
    AGES_FORWARD(montage_cook_entry(*ctx->core, skeleton, desc, out));
}
ages_result AGES_CALL api_graph_cook(ages_plugin_ctx* ctx, ages_asset_id skeleton, const ages_anim_graph_desc* desc,
                                     const ages_writer* out, ages_ag_diagnostic* diags, uint32_t diag_capacity,
                                     uint32_t* diag_count)
{
    AGES_FORWARD(graph_cook(*ctx->core, skeleton, desc, out, diags, diag_capacity, diag_count));
}
ages_result AGES_CALL api_graph_info(ages_plugin_ctx* ctx, ages_asset_id graph, ages_anim_graph_info* out)
{
    AGES_FORWARD(graph_info(*ctx->core, graph, out));
}
ages_result AGES_CALL api_graph_param(ages_plugin_ctx* ctx, ages_asset_id graph, uint32_t index, ages_ag_param* out)
{
    AGES_FORWARD(graph_param(*ctx->core, graph, index, out));
}
ages_result AGES_CALL api_blend_space_weights(ages_plugin_ctx* ctx, ages_asset_id space, float x, float y,
                                              ages_blend_weight* out, uint32_t capacity, uint32_t* out_count)
{
    AGES_FORWARD(blend_space_weights_entry(*ctx->core, space, x, y, out, capacity, out_count));
}
ages_result AGES_CALL api_montage_info(ages_plugin_ctx* ctx, ages_asset_id montage, ages_montage_info* out)
{
    AGES_FORWARD(montage_info_entry(*ctx->core, montage, out));
}
ages_result AGES_CALL api_instance_create(ages_plugin_ctx* ctx, const ages_animgraph_instance_desc* desc,
                                          ages_animgraph_instance* out)
{
    AGES_FORWARD(instance_create(*ctx->core, desc, out));
}
ages_result AGES_CALL api_instance_destroy(ages_plugin_ctx* ctx, ages_animgraph_instance instance)
{
    AGES_FORWARD(instance_destroy(*ctx->core, instance));
}
ages_result AGES_CALL api_instance_reset(ages_plugin_ctx* ctx, ages_animgraph_instance instance)
{
    AGES_FORWARD(instance_reset(*ctx->core, instance));
}
ages_result AGES_CALL api_set_params(ages_plugin_ctx* ctx, const ages_animgraph_param_cmd* cmds, uint32_t count,
                                     uint32_t* out_failed)
{
    AGES_FORWARD(set_params(*ctx->core, cmds, count, out_failed));
}
ages_result AGES_CALL api_montage_commands(ages_plugin_ctx* ctx, const ages_animgraph_montage_cmd* cmds,
                                           uint32_t count, uint32_t* out_failed)
{
    AGES_FORWARD(montage_commands(*ctx->core, cmds, count, out_failed));
}
void AGES_CALL api_evaluate_range(ages_plugin_ctx* ctx, const ages_animgraph_frame* frame, uint32_t begin,
                                  uint32_t end, uint32_t worker_index)
{
    if (ctx) evaluate_range(*ctx->core, frame, begin, end, worker_index);
}
ages_result AGES_CALL api_instance_nodes(ages_plugin_ctx* ctx, ages_animgraph_instance instance,
                                         ages_animgraph_node_state* out, uint32_t capacity, uint32_t* out_count)
{
    AGES_FORWARD(instance_nodes(*ctx->core, instance, out, capacity, out_count));
}
ages_result AGES_CALL api_instance_machines(ages_plugin_ctx* ctx, ages_animgraph_instance instance,
                                            ages_animgraph_machine_state* out, uint32_t capacity,
                                            uint32_t* out_count)
{
    AGES_FORWARD(instance_machines(*ctx->core, instance, out, capacity, out_count));
}
ages_result AGES_CALL api_instance_montages(ages_plugin_ctx* ctx, ages_animgraph_instance instance,
                                            ages_animgraph_montage_state* out, uint32_t capacity,
                                            uint32_t* out_count)
{
    AGES_FORWARD(instance_montages(*ctx->core, instance, out, capacity, out_count));
}

const ages_animgraph_api kApi = {
    sizeof(ages_animgraph_api),
    AGES_ANIMGRAPH_API_MINOR,
    api_asset_register,
    api_asset_unregister,
    api_asset_info,
    api_blend_profile_cook,
    api_blend_space_cook,
    api_montage_cook,
    api_graph_cook,
    api_graph_info,
    api_graph_param,
    api_blend_space_weights,
    api_montage_info,
    api_instance_create,
    api_instance_destroy,
    api_instance_reset,
    api_set_params,
    api_montage_commands,
    api_evaluate_range,
    api_instance_nodes,
    api_instance_machines,
    api_instance_montages,
};

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc),
    AGES_PLUGIN_DESC_VERSION,
    AGES_ABI_MAJOR,
    AGES_ABI_MINOR,
    AGES_ANIMGRAPH_SYSTEM_NAME,
    "animgraph 1.0",
    AGES_ANIMGRAPH_API_MAJOR,
    AGES_ANIMGRAPH_API_MINOR,
    AGES_ANIMGRAPH_STATE_SCHEMA,
    AGES_ANIMGRAPH_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS,
    plugin_init,
    plugin_shutdown,
    plugin_state_save,
    plugin_state_load,
    plugin_query,
    &kApi,
};

}  // namespace
}  // namespace animgraph
}  // namespace ages

AGES_PLUGIN_ENTRY(animgraph)
{
    return host_abi_major == AGES_ABI_MAJOR ? &ages::animgraph::kDesc : nullptr;
}
