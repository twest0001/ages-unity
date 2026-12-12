// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Registered graphs and image descriptors, both sorted by their host id.
#include "tg_internal.hpp"

namespace ages {
namespace tg {
namespace {

uint32_t graph_slot(const ages_plugin_ctx& ctx, uint64_t id)
{
    uint32_t lo = 0, hi = ctx.graphs.size();
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        if (ctx.graphs[mid]->id < id) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

uint32_t image_slot(const ages_plugin_ctx& ctx, uint64_t id)
{
    uint32_t lo = 0, hi = ctx.images.size();
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        if (ctx.images[mid].id < id) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

uint32_t instances_of(const ages_plugin_ctx& ctx, uint64_t graph_id)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < ctx.instances.size(); ++i)
        if (ctx.instance_data[ctx.instances.index_at(i)]->graph_id == graph_id) ++n;
    return n;
}

}  // namespace
}  // namespace tg
}  // namespace ages

ages::tg::Graph* ages_plugin_ctx::graph(uint64_t id) const
{
    const uint32_t at = ::ages::tg::graph_slot(*this, id);
    return at < graphs.size() && graphs[at]->id == id ? graphs[at] : nullptr;
}

const ages::tg::Image* ages_plugin_ctx::image(uint64_t id) const
{
    const uint32_t at = ::ages::tg::image_slot(*this, id);
    return at < images.size() && images[at].id == id ? &images[at] : nullptr;
}

namespace ages {
namespace tg {

ages_result AGES_CALL graph_diagnose(ages_plugin_ctx* ctx, ages_cview blob, ages_tg_diagnostic* out_diags,
                                     uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out_diags) || !blob.data || blob.stride != 1) return AGES_ERR_INVALID_ARG;
    Diagnostics diags = {out_diags, capacity, 0, AGES_OK};
    Graph* g = nullptr;
    const ages_result r = parse_graph(ctx->catalog, ctx->host, blob.data, blob.count, &diags, &g);
    free_graph(ctx->host, g);
    *out_count = diags.count;
    return r == AGES_ERR_OUT_OF_MEMORY ? r : AGES_OK;
}

ages_result AGES_CALL graph_register(ages_plugin_ctx* ctx, uint64_t graph_id, ages_cview blob)
{
    if (!ctx || !blob.data || blob.stride != 1) return AGES_ERR_INVALID_ARG;
    const uint32_t at = graph_slot(*ctx, graph_id);
    const bool replacing = at < ctx->graphs.size() && ctx->graphs[at]->id == graph_id;
    if (ctx->plan.open && ctx->plan.graph_id == graph_id) return AGES_ERR_STATE;
    if (!replacing && ctx->graphs.size() >= AGES_TG_MAX_GRAPHS) return AGES_ERR_STATE;
    Diagnostics diags = {nullptr, 0, 0, AGES_OK};
    Graph* g = nullptr;
    const ages_result r = parse_graph(ctx->catalog, ctx->host, blob.data, blob.count, &diags, &g);
    if (r != AGES_OK) {
        ctx->host.logf(AGES_LOG_WARN, "texgraph", "graph %llu refused: error %d", (unsigned long long)graph_id, r);
        return r;
    }
    g->id = graph_id;
    if (replacing) {
        free_graph(ctx->host, ctx->graphs[at]);
        ctx->graphs[at] = g;
    } else if (!ctx->graphs.insert(at, g)) {
        free_graph(ctx->host, g);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    // Instances created or loaded before this registration take the new
    // parameter list, keeping values that still match.
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < ctx->instances.size(); ++i) {
        Instance* inst = ctx->instance_data[ctx->instances.index_at(i)];
        if (inst->graph_id != graph_id) continue;
        if (!instance_rematch(ctx->host, inst, *g)) result = AGES_ERR_OUT_OF_MEMORY;
        ++inst->revision;
    }
    return result;
}

ages_result AGES_CALL graph_unregister(ages_plugin_ctx* ctx, uint64_t graph_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const uint32_t at = graph_slot(*ctx, graph_id);
    if (at >= ctx->graphs.size() || ctx->graphs[at]->id != graph_id) return AGES_ERR_NOT_FOUND;
    if (instances_of(*ctx, graph_id)) return AGES_ERR_STATE;
    free_graph(ctx->host, ctx->graphs[at]);
    ctx->graphs.remove_at(at);
    return AGES_OK;
}

ages_result AGES_CALL graph_info(ages_plugin_ctx* ctx, uint64_t graph_id, ages_tg_graph_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    const Graph* g = ctx->graph(graph_id);
    if (!g) return AGES_ERR_NOT_FOUND;
    out->size = sizeof(*out);
    out->version = AGES_TG_GRAPH_INFO_VERSION;
    out->graph_id = graph_id;
    out->content_hash = g->header->content_hash;
    out->node_count = g->header->node_count;
    out->param_count = g->header->param_count;
    out->output_count = g->header->output_count;
    out->instance_count = instances_of(*ctx, graph_id);
    out->default_log2_width = g->header->default_log2_width;
    out->default_log2_height = g->header->default_log2_height;
    return AGES_OK;
}

ages_result AGES_CALL graph_params(ages_plugin_ctx* ctx, uint64_t graph_id, uint32_t first, uint32_t count,
                                   ages_tg_param_info* out, uint32_t* out_total)
{
    if (!ctx || !out_total || (count && !out)) return AGES_ERR_INVALID_ARG;
    const Graph* g = ctx->graph(graph_id);
    if (!g) return AGES_ERR_NOT_FOUND;
    const uint32_t total = g->header->param_count;
    *out_total = total;
    if (first > total || count > total - first) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_tg_param_def& p = g->params[first + i];
        ages_tg_param_info& o = out[i];
        o.name = g->strings + p.name_str;
        o.name_id = p.name_id;
        o.type = p.type;
        o.enum_id = p.enum_id;
        o.flags = p.flags;
        memcpy(o.def_value, p.def_value, sizeof(o.def_value));
        o.min_value = p.min_value;
        o.max_value = p.max_value;
    }
    return AGES_OK;
}

ages_result AGES_CALL graph_outputs(ages_plugin_ctx* ctx, uint64_t graph_id, uint32_t first, uint32_t count,
                                    ages_tg_output_info* out, uint32_t* out_total)
{
    if (!ctx || !out_total || (count && !out)) return AGES_ERR_INVALID_ARG;
    const Graph* g = ctx->graph(graph_id);
    if (!g) return AGES_ERR_NOT_FOUND;
    const uint32_t total = g->header->output_count;
    *out_total = total;
    if (first > total || count > total - first) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_tg_output_def& d = g->outputs[first + i];
        ages_tg_output_info& o = out[i];
        o.name = g->strings + d.name_str;
        o.name_id = d.name_id;
        o.format = d.format;
        o.log2_width = d.log2_width;
        o.log2_height = d.log2_height;
        o.flags = d.flags;
        // The declared channel count; AUTO outputs are resolved by each plan.
        o.channels = d.format == AGES_TG_FORMAT_AUTO ? 4 : int32_t(format_channels(d.format));
    }
    return AGES_OK;
}

ages_result AGES_CALL image_register(ages_plugin_ctx* ctx, uint64_t image_id, const ages_tg_image_desc* desc)
{
    if (!ctx || !desc || image_id == 0 || desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_TG_IMAGE_DESC_VERSION) return AGES_ERR_VERSION;
    if (!desc->width || !desc->height || desc->width > 16384 || desc->height > 16384 ||
        desc->format <= AGES_TG_FORMAT_AUTO || desc->format > AGES_TG_FORMAT_RGBA32F)
        return AGES_ERR_INVALID_ARG;
    const Image image = {image_id, *desc};
    const uint32_t at = image_slot(*ctx, image_id);
    if (at < ctx->images.size() && ctx->images[at].id == image_id) {
        ctx->images[at] = image;
        return AGES_OK;
    }
    if (ctx->images.size() >= AGES_TG_MAX_IMAGES) return AGES_ERR_STATE;
    return ctx->images.insert(at, image) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

ages_result AGES_CALL image_unregister(ages_plugin_ctx* ctx, uint64_t image_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const uint32_t at = image_slot(*ctx, image_id);
    if (at >= ctx->images.size() || ctx->images[at].id != image_id) return AGES_ERR_NOT_FOUND;
    ctx->images.remove_at(at);
    return AGES_OK;
}

}  // namespace tg
}  // namespace ages
