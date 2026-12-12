// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Hot-swap state: instances, edited components, views, then grass and foliage.
// Assets are not saved: the host registers them again before state_load.
#include "terrain_core.hpp"

#include <string.h>

namespace ages::terrain {
namespace {

constexpr uint32_t kChunkInstances = AGES_FOURCC('T', 'R', 'N', 'I');
constexpr uint32_t kChunkEdits = AGES_FOURCC('T', 'R', 'N', 'E');
constexpr uint32_t kChunkViews = AGES_FOURCC('T', 'R', 'N', 'V');

struct InstanceRecord {
    uint64_t asset_id;
    ages_vec3 origin;
    uint32_t content_version;
    ages_terrain_lod_settings lod;
    uint32_t layer_count;
    uint32_t edited;
    ages_terrain_layer_desc layers[AGES_TERRAIN_MAX_LAYERS];
    ages_terrain_layout layout;
};
AGES_STATIC_ASSERT(sizeof(InstanceRecord) == 480, "no padding in the state blob");

// Copy one component's samples (with its border) between a grid plane and the blob.
template <class T>
bool save_block(BlobWriter& w, const T* plane, uint32_t grid_x, uint32_t x0, uint32_t y0, uint32_t side)
{
    for (uint32_t y = 0; y < side; ++y)
        if (!w.write(plane + size_t(y0 + y) * grid_x + x0, side * sizeof(T))) return false;
    return true;
}

template <class T>
ages_result load_block(BlobReader& r, T* plane, uint32_t grid_x, uint32_t x0, uint32_t y0, uint32_t side)
{
    for (uint32_t y = 0; y < side; ++y) {
        const ages_result res = r.read(plane + size_t(y0 + y) * grid_x + x0, side * sizeof(T));
        if (res != AGES_OK) return res;
    }
    return AGES_OK;
}

void save_edits(BlobWriter& w, const Terrain& t, uint32_t dense)
{
    const Grid& g = t.grid;
    uint32_t dirty = 0;
    for (uint32_t i = 0; i < t.dirty_components.size(); ++i) dirty += t.dirty_components[i] != 0;
    w.begin_chunk(kChunkEdits, 1, AGES_CHUNK_REQUIRED);
    w.put(dense);
    w.put(dirty);
    const uint32_t q = g.quads_per_component, side = q + 1u;
    for (uint32_t c = 0; c < t.dirty_components.size(); ++c) {
        if (!t.dirty_components[c]) continue;
        const uint32_t x0 = (c % g.layout.components_x) * q, y0 = (c / g.layout.components_x) * q;
        w.put(c);
        save_block(w, g.heights, g.grid_x, x0, y0, side);
        for (uint32_t l = 0; l < g.layer_count; ++l)
            save_block(w, g.weights + size_t(l) * g.grid_x * g.grid_y, g.grid_x, x0, y0, side);
        save_block(w, t.own_visibility.data(), g.grid_x, x0, y0, side);
    }
    w.end_chunk();
}

ages_result load_instances(ages_plugin_ctx* ctx, BlobReader& r)
{
    ages_result res = ctx->terrain_ids.load(r);
    if (res != AGES_OK) return res;
    for (uint32_t i = 0; i < ctx->terrain_ids.size(); ++i) {
        if (ctx->terrain_ids.index_at(i) >= AGES_TERRAIN_MAX_TERRAINS) return AGES_ERR_CORRUPT_DATA;
        InstanceRecord rec{};
        res = r.get(&rec);
        if (res != AGES_OK) return res;
        ages_terrain_desc desc{};
        desc.size = sizeof(desc);
        desc.version = AGES_TERRAIN_DESC_VERSION;
        desc.asset_id = rec.asset_id;
        desc.origin = rec.origin;
        desc.lod = rec.lod;
        const uint64_t id = ctx->terrain_ids.id_at(i);
        res = create_instance(ctx, id, desc);
        if (res != AGES_OK) return res;
        Terrain& t = *ctx->terrains[HandlePool::index(id)];
        // The asset must be the one that was saved.
        if (memcmp(&t.grid.layout, &rec.layout, sizeof(rec.layout)) != 0 || t.grid.layer_count != rec.layer_count)
            return AGES_ERR_CORRUPT_DATA;
        memcpy(t.layers, rec.layers, sizeof(t.layers));
        t.content_version = rec.content_version;
    }
    return AGES_OK;
}

ages_result load_edits(ages_plugin_ctx* ctx, BlobReader& r)
{
    uint32_t dense = 0, dirty = 0;
    ages_result res = r.get(&dense);
    if (res == AGES_OK) res = r.get(&dirty);
    if (res != AGES_OK) return res;
    if (dense >= ctx->terrain_ids.size()) return AGES_ERR_CORRUPT_DATA;
    Terrain& t = *ctx->terrains[ctx->terrain_ids.index_at(dense)];
    if (dirty > t.dirty_components.size()) return AGES_ERR_CORRUPT_DATA;
    res = ensure_editable(ctx, t);
    if (res != AGES_OK) return res;
    const Grid& g = t.grid;
    const uint32_t q = g.quads_per_component, side = q + 1u;
    for (uint32_t i = 0; i < dirty; ++i) {
        uint32_t c = 0;
        res = r.get(&c);
        if (res != AGES_OK) return res;
        if (c >= t.dirty_components.size()) return AGES_ERR_CORRUPT_DATA;
        const uint32_t x0 = (c % g.layout.components_x) * q, y0 = (c / g.layout.components_x) * q;
        res = load_block(r, t.own_heights.data(), g.grid_x, x0, y0, side);
        for (uint32_t l = 0; res == AGES_OK && l < g.layer_count; ++l)
            res = load_block(r, t.own_weights.data() + size_t(l) * g.grid_x * g.grid_y, g.grid_x, x0, y0, side);
        if (res == AGES_OK) res = load_block(r, t.own_visibility.data(), g.grid_x, x0, y0, side);
        if (res != AGES_OK) return res;
        t.dirty_components[c] = 1;
    }
    // Neighbours of a loaded block share its border samples: recompute all.
    for (uint32_t c = 0; c < t.dirty_components.size(); ++c) update_component_range(t, c);
    return AGES_OK;
}

ages_result load_views(ages_plugin_ctx* ctx, BlobReader& r)
{
    CoreState& core = *ctx->core;
    ages_result res = core.view_ids.load(r);
    if (res != AGES_OK) return res;
    for (uint32_t i = 0; i < core.view_ids.size(); ++i) {
        const uint32_t index = core.view_ids.index_at(i);
        uint64_t terrain = 0;
        res = r.get(&terrain);
        if (res != AGES_OK) return res;
        if (index >= kMaxViewSlots || !ctx->terrain_ids.valid(terrain)) return AGES_ERR_CORRUPT_DATA;
        core.views[index].terrain = terrain;
    }
    return AGES_OK;
}

void reset_state(ages_plugin_ctx* ctx)
{
    vegetation_reset(ctx);
    for (uint32_t i = 0; i < AGES_TERRAIN_MAX_TERRAINS; ++i) destroy_instance(ctx, i);
    ctx->terrain_ids.clear();
    ctx->core->view_ids.clear();
    memset(ctx->core->views, 0, sizeof(ctx->core->views));
}

ages_result load_all(ages_plugin_ctx* ctx, BlobReader& r)
{
    ages_state_chunk chunk{};
    bool instances = false;
    while (r.next_chunk(&chunk)) {
        ages_result res;
        if (chunk.tag == kChunkInstances) {
            if (instances || chunk.version != 1) return AGES_ERR_CORRUPT_DATA;
            res = load_instances(ctx, r);
            instances = true;
        } else if (!instances) {
            return AGES_ERR_CORRUPT_DATA; // instances come first
        } else if (chunk.tag == kChunkEdits) {
            if (chunk.version != 1) return AGES_ERR_VERSION;
            res = load_edits(ctx, r);
        } else if (chunk.tag == kChunkViews) {
            if (chunk.version != 1) return AGES_ERR_VERSION;
            res = load_views(ctx, r);
        } else {
            res = vegetation_load_chunk(ctx, r, chunk);
            if (res == AGES_ERR_NOT_FOUND) {
                if (chunk.flags & AGES_CHUNK_REQUIRED) return AGES_ERR_CORRUPT_DATA;
                res = AGES_OK;
            }
        }
        if (res != AGES_OK) return res;
    }
    return instances ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

} // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, "terrain", AGES_TERRAIN_STATE_SCHEMA);

    w.begin_chunk(kChunkInstances, 1, AGES_CHUNK_REQUIRED);
    ctx->terrain_ids.save(w);
    for (uint32_t i = 0; i < ctx->terrain_ids.size(); ++i) {
        const Terrain& t = *ctx->terrains[ctx->terrain_ids.index_at(i)];
        InstanceRecord rec{};
        rec.asset_id = t.asset_id;
        rec.origin = t.origin;
        rec.content_version = t.content_version;
        rec.lod = t.lod;
        rec.layer_count = t.grid.layer_count;
        rec.edited = t.own_heights.empty() ? 0u : 1u;
        memcpy(rec.layers, t.layers, sizeof(rec.layers));
        rec.layout = t.grid.layout;
        w.put(rec);
    }
    w.end_chunk();

    for (uint32_t i = 0; i < ctx->terrain_ids.size(); ++i) {
        const Terrain& t = *ctx->terrains[ctx->terrain_ids.index_at(i)];
        if (!t.own_heights.empty()) save_edits(w, t, i);
    }

    w.begin_chunk(kChunkViews, 1, AGES_CHUNK_REQUIRED);
    ctx->core->view_ids.save(w);
    for (uint32_t i = 0; i < ctx->core->view_ids.size(); ++i)
        w.put(ctx->core->views[ctx->core->view_ids.index_at(i)].terrain);
    w.end_chunk();

    if (!vegetation_save(ctx, w)) return AGES_ERR_OUT_OF_MEMORY;
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->terrain_ids.size() || ctx->core->view_ids.size()) return AGES_ERR_STATE;
    BlobReader r;
    ages_result res = r.open(blob, blob_size, "terrain");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_TERRAIN_STATE_SCHEMA) return AGES_ERR_VERSION;
    res = load_all(ctx, r);
    if (res != AGES_OK) reset_state(ctx); // leave the context valid and empty
    return res;
}

} // namespace ages::terrain
