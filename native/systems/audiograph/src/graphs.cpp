// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The registered graphs (control thread only).
#include "src/api.hpp"
#include "src/slots.hpp"

namespace ages {
namespace ag {

GraphEntry* graph_lookup(ages_plugin_ctx& ctx, uint64_t graph_id)
{
    uint32_t i;
    return ctx.graph_ids.find(graph_id, &i) ? &ctx.graphs[i] : nullptr;
}

void graphs_shutdown(ages_plugin_ctx& ctx)
{
    for (uint32_t i = 0; i < ctx.graphs.size(); ++i) plan_release(ctx.graphs[i].plan);
    ctx.graphs.reset();
    ctx.graph_ids.clear();
}

ages_result AGES_CALL graph_register(ages_plugin_ctx* ctx, uint64_t graph_id, ages_cview blob, uint32_t flags)
{
    if (!ctx || !graph_id || !blob.data || !blob.count || blob.stride > 1 ||
        (flags & ~(AGES_AG_REGISTER_RETAIN | AGES_AG_REGISTER_LIVE_UPDATE)))
        return AGES_ERR_INVALID_ARG;
    GraphEntry* entry = graph_lookup(*ctx, graph_id);
    if (entry && entry->instances && !(flags & AGES_AG_REGISTER_LIVE_UPDATE)) return AGES_ERR_STATE;

    uint32_t index = 0;
    if (entry) {
        index = (uint32_t)(entry - ctx->graphs.data());
    } else {
        while (index < ctx->graphs.size() && ctx->graphs[index].plan) ++index;
        if (index >= AGES_AG_MAX_GRAPHS) return AGES_ERR_OUT_OF_MEMORY;
    }

    Plan* plan = nullptr;
    ages_result r = plan_create(ctx->host, ctx->catalog, blob.data, blob.count,
                                (flags & AGES_AG_REGISTER_RETAIN) != 0, &plan);
    if (r < 0) return r;
    if (entry) {
        if (entry->instances) r = instances_live_update(*ctx, index, plan);
        if (r < 0) {
            plan_release(plan);
            return r;
        }
        plan_release(entry->plan);
        entry->plan = plan;
        return AGES_OK;
    }
    if ((index == ctx->graphs.size() && !ctx->graphs.push(GraphEntry{0, nullptr, 0, 0})) ||
        !ctx->graph_ids.set(graph_id, index)) {
        plan_release(plan);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->graphs[index] = GraphEntry{graph_id, plan, 0, 0};
    return AGES_OK;
}

ages_result AGES_CALL graph_unregister(ages_plugin_ctx* ctx, uint64_t graph_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    GraphEntry* entry = graph_lookup(*ctx, graph_id);
    if (!entry) return AGES_ERR_NOT_FOUND;
    if (entry->instances) return AGES_ERR_STATE;
    plan_release(entry->plan);
    *entry = GraphEntry{0, nullptr, 0, 0};
    ctx->graph_ids.erase(graph_id);
    return AGES_OK;
}

ages_result AGES_CALL graph_info(ages_plugin_ctx* ctx, uint64_t graph_id, ages_ag_graph_info* out)
{
    if (!ctx || !out || out->size < sizeof *out || out->version < AGES_AG_GRAPH_INFO_VERSION)
        return AGES_ERR_INVALID_ARG;
    const GraphEntry* entry = graph_lookup(*ctx, graph_id);
    if (!entry) return AGES_ERR_NOT_FOUND;
    const ages_ag_graph_header& h = *entry->plan->view.header;
    out->graph_id = graph_id;
    out->content_hash = h.content_hash;
    out->input_count = h.input_count;
    out->output_count = h.output_count;
    out->node_count = h.node_count;
    out->channels = h.channels;
    out->layout = h.layout;
    out->flags = entry->plan->finished_output != AGES_AG_NONE ? AGES_AG_GRAPH_ONE_SHOT : 0;
    out->instance_count = entry->instances;
    out->_pad0 = 0;
    return AGES_OK;
}

ages_result AGES_CALL graph_vertices(ages_plugin_ctx* ctx, uint64_t graph_id, int32_t side, uint32_t first,
                                     uint32_t count, ages_ag_vertex_info* out, uint32_t* out_total)
{
    if (!ctx || !out_total || (count && !out) || (side != AGES_AG_SIDE_INPUT && side != AGES_AG_SIDE_OUTPUT))
        return AGES_ERR_INVALID_ARG;
    const GraphEntry* entry = graph_lookup(*ctx, graph_id);
    if (!entry) return AGES_ERR_NOT_FOUND;
    const GraphView& v = entry->plan->view;
    const bool input = side == AGES_AG_SIDE_INPUT;
    const uint32_t total = input ? v.header->input_count : v.header->output_count;
    *out_total = total;
    for (uint32_t k = 0; k < count && first < total && k < total - first; ++k) {
        const uint32_t i = first + k;
        ages_ag_vertex_info info = {};
        if (input) {
            const ages_ag_input_def& d = v.inputs[i];
            info.name = v.strings + d.name_str;
            info.name_id = d.name_id;
            info.type = d.type;
            info.enum_id = d.enum_id;
            info.role = d.role;
            info.flags = d.flags;
            info.array_capacity = d.array_capacity;
            if (d.default_literal != AGES_AG_NONE && !type_is_array(d.type))
                info.default_bits = v.literals[d.default_literal].bits;
        } else {
            const ages_ag_output_def& d = v.outputs[i];
            info.name = v.strings + d.name_str;
            info.name_id = d.name_id;
            info.type = d.type;
            info.role = d.role;
            info.flags = d.flags;
        }
        out[k] = info;
    }
    return AGES_OK;
}

ages_result AGES_CALL graph_find_vertex(ages_plugin_ctx* ctx, uint64_t graph_id, int32_t side, uint32_t name_id,
                                        uint32_t* out_index)
{
    if (!ctx || !out_index || (side != AGES_AG_SIDE_INPUT && side != AGES_AG_SIDE_OUTPUT)) return AGES_ERR_INVALID_ARG;
    const GraphEntry* entry = graph_lookup(*ctx, graph_id);
    if (!entry) return AGES_ERR_NOT_FOUND;
    const GraphView& v = entry->plan->view;
    const bool input = side == AGES_AG_SIDE_INPUT;
    const uint32_t total = input ? v.header->input_count : v.header->output_count;
    for (uint32_t i = 0; i < total; ++i) {
        if ((input ? v.inputs[i].name_id : v.outputs[i].name_id) != name_id) continue;
        *out_index = i;
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

} // namespace ag
} // namespace ages
