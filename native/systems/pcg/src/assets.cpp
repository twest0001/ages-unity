// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Graph assets: copy, validate, compile; recompile users of a changed subgraph.
#include "src/internal.hpp"

namespace ages {
namespace pcg {
namespace {

uint32_t asset_lower_bound(const ages_plugin_ctx* ctx, uint64_t id)
{
    uint32_t lo = 0, hi = ctx->assets.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (ctx->assets[mid]->id < id) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

bool compile_asset(ages_plugin_ctx* ctx, Asset* a)
{
    CompiledGraph* g = compile_graph(ctx, a->id, a->blob, &a->diags);
    if (!g) return false;
    graph_release(a->graph);  // running cells keep their own reference until cancelled
    a->graph = g;
    a->errors = a->warnings = 0;
    for (const ages_pcg_diag& d : a->diags) {
        if (d.severity >= AGES_LOG_ERROR) ++a->errors;
        else ++a->warnings;
        ctx->host.logf(d.severity, kSystem, "graph %llu node %d: %s", static_cast<unsigned long long>(a->id),
                       int(d.node_index), d.message);
    }
    return true;
}

// Recompile every other asset that inlines (or misses) `id`.
void recompile_users(ages_plugin_ctx* ctx, uint64_t id)
{
    for (Asset* a : ctx->assets) {
        if (a->id == id) continue;
        bool uses = false;
        for (uint64_t sub : a->graph->subgraphs) uses = uses || sub == id;
        if (!uses) continue;
        if (compile_asset(ctx, a)) graph_changed(ctx, a->id, false);
    }
}

void free_asset(ages_plugin_ctx* ctx, Asset* a)
{
    graph_release(a->graph);
    ctx->host.free(a->blob.data);
    ctx->host.destroy(a);
}

}  // namespace

Asset* find_asset(ages_plugin_ctx* ctx, uint64_t id)
{
    const uint32_t at = asset_lower_bound(ctx, id);
    return at < ctx->assets.size() && ctx->assets[at]->id == id ? ctx->assets[at] : nullptr;
}

ages_result asset_register(ages_plugin_ctx* ctx, uint64_t id, ages_cview blob, ages_pcg_asset_info* out)
{
    if (!ctx || !blob.data || blob.stride > 1 || blob.count > (1ull << 30)) return AGES_ERR_INVALID_ARG;
    if (out && out->size < sizeof *out) return AGES_ERR_INVALID_ARG;
    BlobCopy copy = {static_cast<uint8_t*>(ctx->host.alloc_bytes(blob.count ? blob.count : 1, 8, AGES_MEM_ASSET)),
                     blob.count};
    if (!copy.data) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(copy.data, blob.data, size_t(blob.count));
    const ages_result checked = blob_check(copy.data, copy.size);
    if (checked < 0) {
        ctx->host.free(copy.data);
        ctx->host.logf(AGES_LOG_ERROR, kSystem, "graph %llu: not a valid graph blob", static_cast<unsigned long long>(id));
        return checked;
    }

    Asset* a = find_asset(ctx, id);
    if (a) {
        const BlobCopy old = a->blob;
        a->blob = copy;
        if (!compile_asset(ctx, a)) {
            a->blob = old;
            ctx->host.free(copy.data);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        ctx->host.free(old.data);
    } else {
        a = ctx->host.create<Asset>(ctx->host);
        if (!a || !ctx->assets.reserve(ctx->assets.size() + 1)) {
            ctx->host.destroy(a);
            ctx->host.free(copy.data);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        a->id = id;
        a->blob = copy;
        if (!compile_asset(ctx, a)) {
            ctx->host.destroy(a);
            ctx->host.free(copy.data);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        ctx->assets.insert(asset_lower_bound(ctx, id), a);
    }
    graph_changed(ctx, id, false);
    recompile_users(ctx, id);

    if (out) {
        const BlobView v = blob_view(a->blob.data);
        out->size = sizeof *out;
        out->version = AGES_PCG_ASSET_INFO_VERSION;
        out->node_count = v.h->node_count;
        out->task_count = a->graph->task_count;
        out->param_count = v.h->param_count;
        out->grid_count = a->graph->grid_count;
        out->error_count = a->errors;
        out->warning_count = a->warnings;
        out->content_crc = a->graph->content_crc;
    }
    return AGES_OK;
}

ages_result asset_unregister(ages_plugin_ctx* ctx, uint64_t id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const uint32_t at = asset_lower_bound(ctx, id);
    if (at >= ctx->assets.size() || ctx->assets[at]->id != id) return AGES_ERR_NOT_FOUND;
    Asset* a = ctx->assets[at];
    ctx->assets.remove_at(at);
    graph_changed(ctx, id, true);
    free_asset(ctx, a);
    recompile_users(ctx, id);
    return AGES_OK;
}

void asset_free_all(ages_plugin_ctx* ctx)
{
    for (Asset* a : ctx->assets) free_asset(ctx, a);
    ctx->assets.clear();
}

}  // namespace pcg
}  // namespace ages
