// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Editor and debugging views of what nodes produced. The READ calls here may run
// concurrently, so they only read.
#include "src/internal.hpp"

namespace ages {
namespace pcg {
namespace {

ages_result bad_gen(ages_plugin_ctx* ctx) { return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG; }

// The cell asked for, or the first generated one.
const Cell* inspect_cell(Generator* g, const ages_pcg_cell_key* key)
{
    if (key) return find_cell(g, *key, nullptr);
    for (const Cell* c : g->cells)
        if (c->has_output) return c;
    return nullptr;
}

// The index'th data a kept node produced for the cell.
ages_result inspect_item(ages_plugin_ctx* ctx, ages_pcg_generator gen, const ages_pcg_cell_key* key, uint32_t node_index,
                         uint32_t index, const Data** out)
{
    Generator* g = find_generator(ctx, gen.id);
    if (!g) return bad_gen(ctx);
    const Cell* c = inspect_cell(g, key);
    if (!c) return AGES_ERR_NOT_FOUND;
    for (const InspectItem& item : c->inspect) {
        if (item.node_index != node_index) continue;
        if (index-- == 0) {
            *out = item.data;
            return AGES_OK;
        }
    }
    return AGES_ERR_NOT_FOUND;
}

}  // namespace

void inspect_drop(World* w, Cell* c, uint32_t node_index)
{
    uint32_t keep = 0;
    for (uint32_t i = 0; i < c->inspect.size(); ++i) {
        const InspectItem item = c->inspect[i];
        if (node_index == AGES_PCG_NONE || item.node_index == node_index) data_release(item.data, w->host);
        else c->inspect[keep++] = item;
    }
    c->inspect.resize(keep);
}

ages_result inspect_set(ages_plugin_ctx* ctx, ages_pcg_generator gen, uint32_t node_index, uint32_t enable)
{
    Generator* g = find_generator(ctx, gen.id);
    if (!g) return bad_gen(ctx);
    World* w = g->world;
    if (!(w->desc.flags & AGES_PCG_WORLD_KEEP_INSPECTION)) return AGES_ERR_STATE;
    const Asset* a = find_asset(ctx, g->desc.graph_asset_id);
    if (node_index >= (a ? a->graph->node_count : AGES_PCG_MAX_GRAPH_NODES)) return AGES_ERR_INVALID_ARG;
    uint32_t at = 0;
    while (at < g->inspect_nodes.size() && g->inspect_nodes[at] != node_index) ++at;
    if (enable) {
        if (at == g->inspect_nodes.size() && !g->inspect_nodes.push(node_index)) return AGES_ERR_OUT_OF_MEMORY;
    } else {
        if (at < g->inspect_nodes.size()) g->inspect_nodes.remove_at(at);
        for (Cell* c : g->cells) inspect_drop(w, c, node_index);
    }
    return AGES_OK;
}

ages_result inspect_data(ages_plugin_ctx* ctx, ages_pcg_generator gen, const ages_pcg_cell_key* cell, uint32_t node_index,
                         ages_pcg_data_info* out, uint32_t capacity, uint32_t* count)
{
    Generator* g = find_generator(ctx, gen.id);
    if (!g) return bad_gen(ctx);
    if (!count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *count = 0;
    const Cell* c = inspect_cell(g, cell);
    if (!c) return AGES_ERR_NOT_FOUND;
    uint32_t total = 0;
    for (const InspectItem& item : c->inspect) total += item.node_index == node_index;
    *count = total;
    if (capacity < total) return AGES_ERR_BUFFER_TOO_SMALL;
    uint32_t n = 0;
    for (const InspectItem& item : c->inspect) {
        if (item.node_index != node_index) continue;
        const Data* d = item.data;
        ages_pcg_data_info info = {};
        info.size = sizeof info;
        info.version = AGES_PCG_DATA_INFO_VERSION;
        info.pin_label = item.pin_label;
        info.kind = d->vt->kind;
        info.element_count = d->vt->element_count ? d->vt->element_count(d) : 0;
        uint32_t attributes = 0;
        if (d->vt->info_attributes) d->vt->info_attributes(d, nullptr, 0, &attributes);
        info.attribute_count = attributes;
        info.tag_count = d->tags.count;
        info.crc = d->crc;
        info.bounds = d->vt->bounds ? d->vt->bounds(d) : empty_box();
        out[n++] = info;
    }
    return AGES_OK;
}

ages_result inspect_attributes(ages_plugin_ctx* ctx, ages_pcg_generator gen, const ages_pcg_cell_key* cell,
                               uint32_t node_index, uint32_t data_index, ages_pcg_attr_info* out, uint32_t capacity,
                               uint32_t* count)
{
    if (!count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *count = 0;
    const Data* d = nullptr;
    const ages_result r = inspect_item(ctx, gen, cell, node_index, data_index, &d);
    if (r < 0) return r;
    return d->vt->info_attributes ? d->vt->info_attributes(d, out, capacity, count) : AGES_OK;
}

ages_result inspect_points(ages_plugin_ctx* ctx, ages_pcg_generator gen, const ages_pcg_cell_key* cell,
                           uint32_t node_index, uint32_t data_index, uint64_t first, ages_view out, uint64_t* count)
{
    if (!count || (out.count && (!out.data || out.stride < sizeof(ages_pcg_point)))) return AGES_ERR_INVALID_ARG;
    *count = 0;
    const Data* d = nullptr;
    ages_result r = inspect_item(ctx, gen, cell, node_index, data_index, &d);
    if (r < 0) return r;
    if (!d->vt->read_points) return AGES_ERR_UNSUPPORTED;
    constexpr uint32_t kChunk = 8;
    ages_pcg_point points[kChunk];
    uint64_t done = 0;
    while (done < out.count) {
        const uint32_t want = out.count - done < kChunk ? uint32_t(out.count - done) : kChunk;
        uint32_t n = 0;
        r = d->vt->read_points(d, first + done, points, want, &n);
        if (r < 0) return r;
        if (!n || n > want) break;
        for (uint32_t i = 0; i < n; ++i)
            memcpy(static_cast<uint8_t*>(out.data) + (done + i) * out.stride, &points[i], sizeof points[i]);
        done += n;
    }
    *count = done;
    return AGES_OK;
}

ages_result inspect_values(ages_plugin_ctx* ctx, ages_pcg_generator gen, const ages_pcg_cell_key* cell,
                           uint32_t node_index, uint32_t data_index, uint32_t name_id, uint64_t first, ages_view out,
                           uint64_t* count)
{
    if (!count || (out.count && !out.data)) return AGES_ERR_INVALID_ARG;
    *count = 0;
    const Data* d = nullptr;
    ages_result r = inspect_item(ctx, gen, cell, node_index, data_index, &d);
    if (r < 0) return r;
    if (!d->vt->read_values || !d->vt->info_attributes) return AGES_ERR_UNSUPPORTED;
    // The domain comes from the attribute list.
    constexpr uint32_t kMaxListed = 256;
    ages_pcg_attr_info listed[kMaxListed];
    uint32_t total = 0;
    d->vt->info_attributes(d, listed, kMaxListed, &total);
    if (total > kMaxListed) total = kMaxListed;
    for (uint32_t i = 0; i < total; ++i) {
        if (listed[i].name_id != name_id) continue;
        if (out.stride < attr_size(listed[i].type)) return AGES_ERR_INVALID_ARG;
        if (out.count > 0xFFFFFFFFu) out.count = 0xFFFFFFFFu;
        uint32_t n = 0;
        r = d->vt->read_values(d, name_id, listed[i].domain, first, out, &n);
        if (r < 0) return r;
        *count = n;
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

ages_result node_stats(ages_plugin_ctx* ctx, ages_pcg_generator gen, ages_pcg_node_stat* out, uint32_t capacity,
                       uint32_t* count)
{
    const Generator* g = find_generator(ctx, gen.id);
    if (!g) return bad_gen(ctx);
    if (!count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *count = g->stats.size();
    if (capacity < g->stats.size()) return AGES_ERR_BUFFER_TOO_SMALL;
    if (g->stats.size()) memcpy(out, g->stats.data(), g->stats.size() * sizeof *out);
    return AGES_OK;
}

}  // namespace pcg
}  // namespace ages
