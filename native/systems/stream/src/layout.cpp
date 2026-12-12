// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "src/layout.hpp"

#include <math.h>
#include <stddef.h>

namespace ages {
namespace stream {

namespace {

constexpr const char* kLog = "stream";

constexpr uint32_t kGridFlags = AGES_STREAM_GRID_3D | AGES_STREAM_GRID_BLOCK_ON_SLOW | AGES_STREAM_GRID_Z_CULLING |
                                AGES_STREAM_GRID_PROXY | AGES_STREAM_GRID_UNALIGNED;
constexpr uint32_t kCellFlags = AGES_STREAM_CELL_ALWAYS_LOADED | AGES_STREAM_CELL_SPATIAL |
                                AGES_STREAM_CELL_BLOCK_ON_SLOW | AGES_STREAM_CELL_PROXY | AGES_STREAM_CELL_2D;

uint64_t align8(uint64_t n) { return (n + 7) & ~uint64_t(7); }

bool finite3(ages_vec3 v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z); }

bool box_ok(const ages_stream_aabb& b)
{
    return finite3(b.min) && finite3(b.max) && b.min.x <= b.max.x && b.min.y <= b.max.y && b.min.z <= b.max.z;
}

// Byte offsets of the sections for these counts.
struct Offsets {
    uint64_t grids, layers, layer_indices, cells, proxies, total;
};

Offsets offsets_for(const LayoutHeader& h)
{
    Offsets o;
    o.grids = sizeof(LayoutHeader);
    o.layers = o.grids + uint64_t(h.grid_count) * sizeof(ages_stream_grid_desc);
    o.layer_indices = o.layers + uint64_t(h.layer_count) * sizeof(ages_stream_layer_desc);
    o.cells = o.layer_indices + align8(uint64_t(h.layer_index_count) * 4);
    o.proxies = o.cells + uint64_t(h.cell_count) * sizeof(ages_stream_cell_desc);
    o.total = o.proxies + uint64_t(h.proxy_count) * sizeof(ages_stream_proxy_desc);
    return o;
}

bool counts_ok(const LayoutHeader& h)
{
    return h.grid_count <= kMaxGrids && h.layer_count <= kMaxLayers && h.layer_index_count <= kMaxLayerIndices &&
           h.cell_count <= kMaxCells && h.proxy_count <= kMaxProxies;
}

// Parents-before-children order. False on a cycle (or out of memory: *oom).
bool order_layers(Host host, const ages_stream_layer_desc* layers, uint32_t count, Array<uint32_t>* order, bool* oom)
{
    *oom = false;
    order->clear();
    Array<uint8_t> mark(host, AGES_MEM_TEMP);  // 0 new, 1 on the stack, 2 placed
    Array<uint32_t> chain(host, AGES_MEM_TEMP);
    if (!mark.resize(count) || !order->reserve(count) || !chain.reserve(count)) {
        *oom = true;
        return false;
    }
    for (uint32_t i = 0; i < count; ++i) {
        chain.clear();
        uint32_t at = i;
        while (at != AGES_STREAM_NONE && mark[at] == 0) {
            mark[at] = 1;
            chain.push(at);
            at = layers[at].parent;
        }
        if (at != AGES_STREAM_NONE && mark[at] == 1) return false;
        for (uint32_t k = chain.size(); k-- > 0;) {
            mark[chain[k]] = 2;
            order->push(chain[k]);
        }
    }
    return true;
}

bool build_lists(ProxyLists* lists, Host host, uint32_t cells, const ages_stream_proxy_desc* proxies,
                 uint32_t count, bool by_source)
{
    lists->first.init(host, AGES_MEM_ASSET);
    lists->items.init(host, AGES_MEM_ASSET);
    if (!lists->first.resize(cells + 1) || !lists->items.resize(count)) return false;
    for (uint32_t i = 0; i < count; ++i)
        ++lists->first[(by_source ? proxies[i].source_cell : proxies[i].proxy_cell) + 1];
    for (uint32_t c = 0; c < cells; ++c) lists->first[c + 1] += lists->first[c];
    Array<uint32_t> at(host, AGES_MEM_TEMP);
    if (!at.append(lists->first.data(), cells + 1)) return false;
    for (uint32_t i = 0; i < count; ++i)
        lists->items[at[by_source ? proxies[i].source_cell : proxies[i].proxy_cell]++] = i;
    return true;
}

template <int Dim>
bool build_tree(StaticRTree<Dim>* tree, Host host, const Layout& l, uint32_t grid, bool flat_cells)
{
    Array<IndexBox<Dim>> boxes(host, AGES_MEM_TEMP);
    Array<uint32_t> values(host, AGES_MEM_TEMP);
    tree->init(host);
    for (uint32_t c = 0; c < l.geom.size(); ++c) {
        const CellGeom& g = l.geom[c];
        if (g.grid != grid || !(g.flags & AGES_STREAM_CELL_SPATIAL)) continue;
        if (((g.flags & AGES_STREAM_CELL_2D) != 0) != flat_cells) continue;
        IndexBox<Dim> b;
        for (int i = 0; i < Dim; ++i) {
            b.min[i] = g.min[i];
            b.max[i] = g.max[i];
        }
        if (!boxes.push(b) || !values.push(c)) return false;
    }
    return tree->build(boxes.data(), values.data(), boxes.size(), l.grids[grid].cell_size);
}

}  // namespace

uint64_t layout_hash(const void* blob, uint64_t size)
{
    // Eight bytes at a time (the blob is a whole number of words), with the
    // header's own hash field taken as zero.
    const uint8_t* p = static_cast<const uint8_t*>(blob);
    uint64_t h = 14695981039346656037ull ^ size;
    for (uint64_t at = 0; at + 8 <= size; at += 8) {
        uint64_t w = 0;
        if (at != offsetof(LayoutHeader, hash)) memcpy(&w, p + at, 8);
        h = (h ^ w) * 1099511628211ull;
        h ^= h >> 29;
    }
    return h;
}

ages_result validate_layout(Host host, const LayoutArrays& a)
{
#define AGES_BAD(...)                                      \
    do {                                                   \
        host.logf(AGES_LOG_ERROR, kLog, __VA_ARGS__);      \
        return AGES_ERR_CORRUPT_DATA;                      \
    } while (0)

    if (a.grid_count > kMaxGrids || a.layer_count > kMaxLayers || a.layer_index_count > kMaxLayerIndices ||
        a.cell_count > kMaxCells || a.proxy_count > kMaxProxies)
        AGES_BAD("layout: counts over the limits");
    if (a.flags & ~AGES_STREAM_LAYOUT_LAYER_AND) AGES_BAD("layout: unknown flags 0x%x", a.flags);

    for (uint32_t i = 0; i < a.grid_count; ++i) {
        const ages_stream_grid_desc& g = a.grids[i];
        if (g.kind != AGES_STREAM_GRID_SQUARE && g.kind != AGES_STREAM_GRID_LOOSE)
            AGES_BAD("layout: grid %u has kind %d", i, g.kind);
        if (!(g.cell_size > 0.0f) || !isfinite(g.cell_size) || !(g.loading_range > 0.0f) ||
            !isfinite(g.loading_range) || !finite3(g.origin))
            AGES_BAD("layout: grid %u has a bad size, range or origin", i);
        if (g.flags & ~kGridFlags) AGES_BAD("layout: grid %u has unknown flags", i);
        if ((g.flags & AGES_STREAM_GRID_3D) && g.kind != AGES_STREAM_GRID_LOOSE)
            AGES_BAD("layout: grid %u is 3D but not loose", i);
        if (g.proxy_source_grid != AGES_STREAM_NONE &&
            (!(g.flags & AGES_STREAM_GRID_PROXY) || g.proxy_source_grid >= a.grid_count || g.proxy_source_grid == i))
            AGES_BAD("layout: grid %u has a bad proxy_source_grid", i);
    }

    for (uint32_t i = 0; i < a.layer_count; ++i) {
        const ages_stream_layer_desc& l = a.layers[i];
        if (l.parent != AGES_STREAM_NONE && l.parent >= a.layer_count) AGES_BAD("layout: layer %u parent", i);
        if (l.initial_state < AGES_STREAM_UNLOADED || l.initial_state > AGES_STREAM_ACTIVATED)
            AGES_BAD("layout: layer %u initial state", i);
    }
    {
        Array<uint32_t> order(host, AGES_MEM_TEMP);
        bool oom = false;
        if (!order_layers(host, a.layers, a.layer_count, &order, &oom)) {
            if (oom) return AGES_ERR_OUT_OF_MEMORY;
            AGES_BAD("layout: layer parents form a cycle");
        }
    }
    for (uint32_t i = 0; i < a.layer_index_count; ++i)
        if (a.layer_indices[i] >= a.layer_count) AGES_BAD("layout: layer index %u out of range", i);

    HashMap64 keys(host);
    if (!keys.reserve(a.cell_count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < a.cell_count; ++i) {
        const ages_stream_cell_desc& c = a.cells[i];
        if (c.grid >= a.grid_count) AGES_BAD("layout: cell %u grid", i);
        if (!box_ok(c.bounds) || !box_ok(c.content)) AGES_BAD("layout: cell %u bounds", i);
        if (c.flags & ~kCellFlags) AGES_BAD("layout: cell %u has unknown flags", i);
        if (((c.flags & AGES_STREAM_CELL_ALWAYS_LOADED) != 0) == ((c.flags & AGES_STREAM_CELL_SPATIAL) != 0))
            AGES_BAD("layout: cell %u must be spatial or always loaded", i);
        if (uint64_t(c.layer_first) + c.layer_count > a.layer_index_count || c.layer_count > a.layer_count)
            AGES_BAD("layout: cell %u layer list", i);
        for (uint32_t k = 1; k < c.layer_count; ++k)
            if (a.layer_indices[c.layer_first + k] <= a.layer_indices[c.layer_first + k - 1])
                AGES_BAD("layout: cell %u layer set is not sorted and unique", i);
        if (keys.find(c.key, nullptr)) AGES_BAD("layout: cell %u repeats a key", i);
        if (!keys.set(c.key, i)) return AGES_ERR_OUT_OF_MEMORY;
    }

    for (uint32_t i = 0; i < a.proxy_count; ++i) {
        const ages_stream_proxy_desc& p = a.proxies[i];
        if (p.proxy_cell >= a.cell_count || p.source_cell >= a.cell_count || p.proxy_cell == p.source_cell)
            AGES_BAD("layout: proxy %u cells", i);
        if (!(a.grids[a.cells[p.proxy_cell].grid].flags & AGES_STREAM_GRID_PROXY))
            AGES_BAD("layout: proxy %u is not in a proxy grid", i);
    }
    return AGES_OK;
#undef AGES_BAD
}

ages_result cook_layout(Host host, const ages_stream_layout_desc* desc, const ages_writer* out)
{
    if (!desc || !out || !out->write) return AGES_ERR_INVALID_ARG;
    if (desc->size < sizeof(ages_stream_layout_desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != 1) return AGES_ERR_VERSION;

    const ages_cview* views[5] = {&desc->grids, &desc->layers, &desc->layer_indices, &desc->cells, &desc->proxies};
    const uint32_t sizes[5] = {sizeof(ages_stream_grid_desc), sizeof(ages_stream_layer_desc), 4,
                               sizeof(ages_stream_cell_desc), sizeof(ages_stream_proxy_desc)};
    const uint64_t limits[5] = {kMaxGrids, kMaxLayers, kMaxLayerIndices, kMaxCells, kMaxProxies};
    for (int i = 0; i < 5; ++i) {
        if (views[i]->count > limits[i]) return AGES_ERR_CORRUPT_DATA;
        if (views[i]->count && (!views[i]->data || views[i]->stride < sizes[i])) return AGES_ERR_INVALID_ARG;
    }

    LayoutHeader h = {};
    h.magic = AGES_STREAM_LAYOUT_MAGIC;
    h.version = AGES_STREAM_LAYOUT_VERSION;
    h.grid_count = uint32_t(desc->grids.count);
    h.layer_count = uint32_t(desc->layers.count);
    h.layer_index_count = uint32_t(desc->layer_indices.count);
    h.cell_count = uint32_t(desc->cells.count);
    h.proxy_count = uint32_t(desc->proxies.count);
    h.flags = desc->flags;
    const Offsets o = offsets_for(h);
    h.total_size = o.total;
    if (o.total > 0xFFFFFFFFull) return AGES_ERR_UNSUPPORTED;

    uint8_t* blob = host.alloc<uint8_t>(o.total, AGES_MEM_TEMP);
    if (!blob) return AGES_ERR_OUT_OF_MEMORY;
    memset(blob, 0, size_t(o.total));
    const uint64_t at[5] = {o.grids, o.layers, o.layer_indices, o.cells, o.proxies};
    for (int i = 0; i < 5; ++i) {
        const uint8_t* src = static_cast<const uint8_t*>(views[i]->data);
        for (uint64_t k = 0; k < views[i]->count; ++k)
            memcpy(blob + at[i] + k * sizes[i], src + k * views[i]->stride, sizes[i]);
    }
    // Padding fields never carry host garbage into the hash.
    for (uint32_t k = 0; k < h.cell_count; ++k)
        memset(blob + o.cells + k * sizeof(ages_stream_cell_desc) + offsetof(ages_stream_cell_desc, _pad0), 0, 4);
    for (uint32_t k = 0; k < h.proxy_count; ++k)
        memset(blob + o.proxies + k * sizeof(ages_stream_proxy_desc) + offsetof(ages_stream_proxy_desc, _pad0), 0, 4);

    LayoutArrays a = {};
    a.grids = reinterpret_cast<const ages_stream_grid_desc*>(blob + o.grids);
    a.layers = reinterpret_cast<const ages_stream_layer_desc*>(blob + o.layers);
    a.layer_indices = reinterpret_cast<const uint32_t*>(blob + o.layer_indices);
    a.cells = reinterpret_cast<const ages_stream_cell_desc*>(blob + o.cells);
    a.proxies = reinterpret_cast<const ages_stream_proxy_desc*>(blob + o.proxies);
    a.grid_count = h.grid_count;
    a.layer_count = h.layer_count;
    a.layer_index_count = h.layer_index_count;
    a.cell_count = h.cell_count;
    a.proxy_count = h.proxy_count;
    a.flags = h.flags;
    ages_result r = validate_layout(host, a);
    if (r >= 0) {
        memcpy(blob, &h, sizeof h);
        h.hash = layout_hash(blob, o.total);
        memcpy(blob, &h, sizeof h);
        r = out->write(out->user, blob, o.total);
    }
    host.free(blob);
    return r;
}

ages_result load_layout(Host host, const Space& space, const void* blob, uint64_t blob_size, Layout** out)
{
    *out = nullptr;
    if (!blob || blob_size < sizeof(LayoutHeader)) return AGES_ERR_CORRUPT_DATA;
    LayoutHeader h;
    memcpy(&h, blob, sizeof h);
    if (h.magic != AGES_STREAM_LAYOUT_MAGIC) return AGES_ERR_CORRUPT_DATA;
    if (h.version != AGES_STREAM_LAYOUT_VERSION) return AGES_ERR_VERSION;
    if (!counts_ok(h)) return AGES_ERR_CORRUPT_DATA;
    const Offsets o = offsets_for(h);
    if (h.total_size != blob_size || o.total != blob_size) return AGES_ERR_CORRUPT_DATA;
    if (layout_hash(blob, blob_size) != h.hash) {
        host.logf(AGES_LOG_ERROR, kLog, "layout: content hash mismatch");
        return AGES_ERR_CORRUPT_DATA;
    }

    Layout* l = host.create<Layout>();
    if (!l) return AGES_ERR_OUT_OF_MEMORY;
    const uint8_t* p = static_cast<const uint8_t*>(blob);
    const auto copy = [&](auto* array, uint64_t offset, uint32_t count) {
        array->init(host, AGES_MEM_ASSET);
        if (!array->resize(count)) return false;
        if (count) memcpy(array->data(), p + offset, size_t(count) * sizeof(*array->data()));
        return true;
    };
    const auto fail = [&](ages_result r) {
        host.destroy(l);
        return r;
    };
    // Copy first (the caller's blob may be unaligned), then validate the copies.
    if (!copy(&l->grids, o.grids, h.grid_count) || !copy(&l->layers, o.layers, h.layer_count) ||
        !copy(&l->layer_indices, o.layer_indices, h.layer_index_count) || !copy(&l->cells, o.cells, h.cell_count) ||
        !copy(&l->proxies, o.proxies, h.proxy_count))
        return fail(AGES_ERR_OUT_OF_MEMORY);

    const LayoutArrays a = {l->grids.data(),  l->layers.data(), l->layer_indices.data(), l->cells.data(),
                            l->proxies.data(), h.grid_count,    h.layer_count,           h.layer_index_count,
                            h.cell_count,      h.proxy_count,   h.flags};
    const ages_result valid = validate_layout(host, a);
    if (valid < 0) return fail(valid);

    l->hash = h.hash;
    l->flags = h.flags;
    l->grid_count = h.grid_count;

    l->layer_order.init(host, AGES_MEM_ASSET);
    l->layer_parents.init(host, AGES_MEM_ASSET);
    l->geom.init(host, AGES_MEM_ASSET);
    l->priority.init(host, AGES_MEM_ASSET);
    l->always_loaded.init(host, AGES_MEM_ASSET);
    l->key_to_cell.init(host);
    bool oom = false;
    if (!order_layers(host, l->layers.data(), h.layer_count, &l->layer_order, &oom) ||
        !l->layer_parents.resize(h.layer_count) || !l->geom.resize(h.cell_count) ||
        !l->priority.resize(h.cell_count) || !l->key_to_cell.reserve(h.cell_count))
        return fail(AGES_ERR_OUT_OF_MEMORY);
    for (uint32_t i = 0; i < h.layer_count; ++i) l->layer_parents[i] = l->layers[i].parent;

    for (uint32_t c = 0; c < h.cell_count; ++c) {
        const ages_stream_cell_desc& d = l->cells[c];
        CellGeom& g = l->geom[c];
        space.box_to_ground(d.bounds, g.min, g.max);
        space.box_to_ground(d.content, g.content_min, g.content_max);
        g.grid = d.grid;
        g.flags = d.flags;
        int64_t priority = d.priority;
        for (uint32_t k = 0; k < d.layer_count; ++k)
            priority += l->layers[l->layer_indices[d.layer_first + k]].priority;
        l->priority[c] = priority;
        if ((d.flags & AGES_STREAM_CELL_ALWAYS_LOADED) && !l->always_loaded.push(c))
            return fail(AGES_ERR_OUT_OF_MEMORY);
        if (!l->key_to_cell.set(d.key, c)) return fail(AGES_ERR_OUT_OF_MEMORY);
    }

    if (!build_lists(&l->by_source, host, h.cell_count, l->proxies.data(), h.proxy_count, true) ||
        !build_lists(&l->by_host, host, h.cell_count, l->proxies.data(), h.proxy_count, false))
        return fail(AGES_ERR_OUT_OF_MEMORY);
    for (uint32_t g = 0; g < h.grid_count; ++g)
        if (!build_tree(&l->flat[g], host, *l, g, true) || !build_tree(&l->solid[g], host, *l, g, false))
            return fail(AGES_ERR_OUT_OF_MEMORY);

    *out = l;
    return AGES_OK;
}

}  // namespace stream
}  // namespace ages
