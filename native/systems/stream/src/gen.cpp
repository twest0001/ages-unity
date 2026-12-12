// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// gen.cpp - ages_stream_api.generate (docs/systems/worldstream/DESIGN.md 9):
// validation, conflict resolution, cell keys, output order and two-call sizing.
// The clustering, grid, cell and proxy rules are in ../epic/.
#include <algorithm>
#include <string.h>

#include "ages/core/array.hpp"
#include "epic/gen_cells.hpp"
#include "epic/gen_clusters.hpp"
#include "epic/gen_proxies.hpp"
#include "src/gen.hpp"
#include "src/gen_space.hpp"

namespace ages {
namespace stream {

namespace {

constexpr const char* kSystem = "stream";
constexpr uint32_t kNone = AGES_STREAM_NONE;

constexpr uint32_t kMaxGrids = 64;
constexpr uint32_t kMaxLayers = 65535;
constexpr uint32_t kMaxProxyLayers = 65535;
constexpr uint32_t kMaxObjects = 1u << 24;
constexpr uint32_t kMaxCells = 1u << 24;
constexpr uint32_t kMaxReferences = 1u << 26;
constexpr uint32_t kMaxLayerIndices = 1u << 26;
constexpr uint32_t kMaxWarnings = 32;  // per call; the rest are only counted
constexpr uint32_t kPlaceGrain = 256;

constexpr uint32_t kGridFlags = AGES_STREAM_GRID_3D | AGES_STREAM_GRID_BLOCK_ON_SLOW | AGES_STREAM_GRID_Z_CULLING |
                                AGES_STREAM_GRID_PROXY | AGES_STREAM_GRID_UNALIGNED;
constexpr uint32_t kObjectFlags = AGES_STREAM_OBJ_SPATIAL | AGES_STREAM_OBJ_BLOCK_ON_SLOW | AGES_STREAM_OBJ_BY_LOCATION;

#define GEN_FAIL(result, ...)                              \
    do {                                                   \
        host.logf(AGES_LOG_ERROR, kSystem, __VA_ARGS__);   \
        return result;                                     \
    } while (0)
#define GEN_INVALID(...) GEN_FAIL(AGES_ERR_INVALID_ARG, __VA_ARGS__)
#define GEN_ALLOC(expr) \
    do {                \
        if (!(expr)) GEN_FAIL(AGES_ERR_OUT_OF_MEMORY, "generate: out of memory"); \
    } while (0)

// A host view of T, read by value so the host's alignment doesn't matter.
template <class T>
struct In {
    const uint8_t* data = nullptr;
    uint64_t stride = 0;
    uint32_t count = 0;

    bool init(const ages_cview& view, uint32_t max_count)
    {
        if (view.count > max_count) return false;
        if (view.count && (!view.data || view.stride < sizeof(T))) return false;
        data = static_cast<const uint8_t*>(view.data);
        stride = view.stride;
        count = uint32_t(view.count);
        return true;
    }
    T operator[](uint32_t i) const
    {
        T value;
        memcpy(&value, data + uint64_t(i) * stride, sizeof value);
        return value;
    }
};

bool finite(float f) { return f - f == 0.0f; }
bool finite(ages_vec3 v) { return finite(v.x) && finite(v.y) && finite(v.z); }

struct Input {
    In<ages_stream_grid_desc> grids;
    In<ages_stream_layer_desc> layers;
    In<uint32_t> layer_indices;
    In<ages_stream_gen_object> objects;
    In<ages_stream_gen_ref> references;
    In<ages_stream_gen_proxy_layer> proxy_layers;
};

// Duplicate values in `names` (sorted in place).
bool has_duplicates(uint32_t* names, uint32_t count)
{
    std::sort(names, names + count);
    for (uint32_t i = 1; i < count; ++i)
        if (names[i] == names[i - 1]) return true;
    return false;
}

ages_result validate(const Host& host, const Input& in)
{
    uint32_t grid_names[kMaxGrids];
    for (uint32_t i = 0; i < in.grids.count; ++i) {
        const ages_stream_grid_desc g = in.grids[i];
        grid_names[i] = g.name_id;
        if (g.kind != AGES_STREAM_GRID_SQUARE && g.kind != AGES_STREAM_GRID_LOOSE)
            GEN_INVALID("generate: grid %u has unknown kind %d", i, g.kind);
        if (!(finite(g.cell_size) && g.cell_size > 0.0f && finite(g.loading_range) && g.loading_range > 0.0f &&
              finite(g.origin)))
            GEN_INVALID("generate: grid %u needs a finite origin and a positive cell size and loading range", i);
        if (g.flags & ~kGridFlags) GEN_INVALID("generate: grid %u has unknown flags 0x%x", i, g.flags);
        if ((g.flags & AGES_STREAM_GRID_PROXY) && g.proxy_source_grid != kNone &&
            (g.proxy_source_grid >= in.grids.count || g.proxy_source_grid == i))
            GEN_INVALID("generate: grid %u has a bad proxy source grid %u", i, g.proxy_source_grid);
    }
    if (has_duplicates(grid_names, in.grids.count)) GEN_INVALID("generate: two grids have the same name");

    Array<uint32_t> names(host, AGES_MEM_TEMP);
    GEN_ALLOC(names.resize(in.layers.count));
    for (uint32_t i = 0; i < in.layers.count; ++i) {
        const ages_stream_layer_desc l = in.layers[i];
        names[i] = l.name_id;
        if (l.parent != kNone && (l.parent >= in.layers.count || l.parent == i))
            GEN_INVALID("generate: layer %u has a bad parent %u", i, l.parent);
        if (l.initial_state < AGES_STREAM_UNLOADED || l.initial_state > AGES_STREAM_ACTIVATED)
            GEN_INVALID("generate: layer %u has a bad initial state %d", i, l.initial_state);
    }
    if (has_duplicates(names.data(), names.size())) GEN_INVALID("generate: two layers have the same name");

    for (uint32_t i = 0; i < in.layer_indices.count; ++i)
        if (in.layer_indices[i] >= in.layers.count)
            GEN_INVALID("generate: layer_indices[%u] = %u is not a layer", i, in.layer_indices[i]);

    for (uint32_t i = 0; i < in.proxy_layers.count; ++i) {
        const ages_stream_gen_proxy_layer p = in.proxy_layers[i];
        if (p.grid >= in.grids.count || !(in.grids[p.grid].flags & AGES_STREAM_GRID_PROXY))
            GEN_INVALID("generate: proxy layer %u needs a proxy grid, not grid %u", i, p.grid);
        if (p.parent != kNone && p.parent >= in.proxy_layers.count)
            GEN_INVALID("generate: proxy layer %u has a bad parent %u", i, p.parent);
        if (p.flags & ~AGES_STREAM_PROXY_LAYER_SPATIAL)
            GEN_INVALID("generate: proxy layer %u has unknown flags 0x%x", i, p.flags);
    }

    for (uint32_t i = 0; i < in.objects.count; ++i) {
        const ages_stream_gen_object o = in.objects[i];
        if (!(finite(o.bounds.min) && finite(o.bounds.max) && o.bounds.min.x <= o.bounds.max.x &&
              o.bounds.min.y <= o.bounds.max.y && o.bounds.min.z <= o.bounds.max.z))
            GEN_INVALID("generate: object %u has bad bounds", i);
        if (o.grid >= in.grids.count || (in.grids[o.grid].flags & AGES_STREAM_GRID_PROXY))
            GEN_INVALID("generate: object %u is on grid %u, which is not a content grid", i, o.grid);
        if (o.layer_count > kMaxLayers ||
            uint64_t(o.layer_first) + o.layer_count > uint64_t(in.layer_indices.count))
            GEN_INVALID("generate: object %u has a bad layer range (%u + %u)", i, o.layer_first, o.layer_count);
        if (o.proxy_layer != kNone && o.proxy_layer >= in.proxy_layers.count)
            GEN_INVALID("generate: object %u has an unknown proxy layer %u", i, o.proxy_layer);
        if (o.flags & ~kObjectFlags) GEN_INVALID("generate: object %u has unknown flags 0x%x", i, o.flags);
    }

    for (uint32_t i = 0; i < in.references.count; ++i) {
        const ages_stream_gen_ref r = in.references[i];
        if (r.from >= in.objects.count || r.to >= in.objects.count)
            GEN_INVALID("generate: reference %u (%u -> %u) is out of range", i, r.from, r.to);
    }
    return AGES_OK;
}

// Canonical (sorted, unique) layer set of every object.
ages_result intern_layer_sets(const Host& host, const Input& in, LayerSets* sets, Array<uint32_t>* out)
{
    GEN_ALLOC(out->resize(in.objects.count));
    Array<uint32_t> scratch(host, AGES_MEM_TEMP);
    for (uint32_t i = 0; i < in.objects.count; ++i) {
        const ages_stream_gen_object o = in.objects[i];
        scratch.clear();
        for (uint32_t k = 0; k < o.layer_count; ++k) GEN_ALLOC(scratch.push(in.layer_indices[o.layer_first + k]));
        std::sort(scratch.begin(), scratch.end());
        const uint32_t count = uint32_t(std::unique(scratch.begin(), scratch.end()) - scratch.begin());
        GEN_ALLOC(sets->intern(scratch.data(), count, &(*out)[i]));
    }
    return AGES_OK;
}

// Reference conflicts are kept and logged only by the call that writes output, so
// a sizing call followed by a data call warns once.
struct Conflicts {
    struct Entry {
        uint32_t kind, object, first;
    };
    enum : uint32_t { kGrid, kLayers, kSpatial };
    Entry entries[kMaxWarnings];
    uint32_t total = 0;

    void add(uint32_t kind, uint32_t object, uint32_t first)
    {
        if (total < kMaxWarnings) entries[total] = Entry{kind, object, first};
        ++total;
    }
    void log(const Host& host) const
    {
        for (uint32_t i = 0; i < total && i < kMaxWarnings; ++i) {
            const Entry& e = entries[i];
            const char* what = e.kind == kGrid     ? "different grids, so the first one's is used"
                               : e.kind == kLayers ? "different layers, so the first one's are used"
                                                   : "spatial and non-spatial, so the cluster is non-spatial";
            host.logf(AGES_LOG_WARN, kSystem, "generate: objects %u and %u are joined by references but have %s",
                      e.first, e.object, what);
        }
        if (total > kMaxWarnings)
            host.logf(AGES_LOG_WARN, kSystem, "generate: %u reference conflicts in all", total);
    }
};

// One record per cluster. The lowest-index member decides grid and layer set; any
// non-spatial member makes the cluster non-spatial; any block-on-slow member makes
// it block; it is placed by location only if every member asks for that.
ages_result merge_clusters(const Host& host, const Input& in, const GroundSpace& space,
                           const Array<uint32_t>& object_cluster, const Array<uint32_t>& object_set,
                           uint32_t cluster_count, Array<CellContent>* out, Conflicts* conflicts)
{
    GEN_ALLOC(out->resize(cluster_count));
    Array<uint32_t> first(host, AGES_MEM_TEMP);
    Array<uint8_t> mixed(host, AGES_MEM_TEMP);  // some members spatial, some not
    GEN_ALLOC(first.resize(cluster_count));
    GEN_ALLOC(mixed.resize(cluster_count));

    uint32_t seen = 0;
    for (uint32_t i = 0; i < in.objects.count; ++i) {
        const ages_stream_gen_object o = in.objects[i];
        const uint32_t c = object_cluster[i];
        const bool spatial = (o.flags & AGES_STREAM_OBJ_SPATIAL) != 0;
        const bool block = (o.flags & AGES_STREAM_OBJ_BLOCK_ON_SLOW) != 0;
        const bool by_location = (o.flags & AGES_STREAM_OBJ_BY_LOCATION) != 0;
        CellContent& cluster = (*out)[c];
        if (c == seen) {  // clusters are numbered by their lowest object
            ++seen;
            first[c] = i;
            cluster = CellContent{o.grid, object_set[i], o.priority, spatial, block, by_location,
                                  ground_box(space, o.bounds)};
            continue;
        }
        if (o.grid != cluster.grid) conflicts->add(Conflicts::kGrid, i, first[c]);
        if (object_set[i] != cluster.set) conflicts->add(Conflicts::kLayers, i, first[c]);
        if (spatial != cluster.spatial && !mixed[c]) {  // once per cluster
            mixed[c] = 1;
            conflicts->add(Conflicts::kSpatial, i, first[c]);
        }
        cluster.spatial = cluster.spatial && spatial;
        cluster.block_on_slow = cluster.block_on_slow || block;
        cluster.by_location = cluster.by_location && by_location;
        if (o.priority < cluster.priority) cluster.priority = o.priority;
        ground_box_add(&cluster.bounds, ground_box(space, o.bounds));
    }
    return AGES_OK;
}

// Square grids take their level count from the bounds of all spatial content.
ages_result setup_grids(const Host& host, const Input& in, const GroundSpace& space,
                        const Array<CellContent>& clusters, GridSetup* out)
{
    GroundBox world = {};
    bool has_world = false;
    for (const CellContent& c : clusters) {
        if (!c.spatial) continue;
        if (!has_world) world = c.bounds;
        ground_box_add(&world, c.bounds);
        has_world = true;
    }
    for (uint32_t i = 0; i < in.grids.count; ++i) {
        const ages_stream_grid_desc g = in.grids[i];
        GridSetup& s = out[i];
        s = GridSetup{};
        s.kind = g.kind;
        s.flags = g.flags;
        double origin[3];
        ground_point(space, g.origin, origin);
        if (g.kind == AGES_STREAM_GRID_SQUARE) {
            if (!square_grid_init(&s.square, origin, g.cell_size, has_world ? world.min : nullptr,
                                  has_world ? world.max : nullptr, !(g.flags & AGES_STREAM_GRID_UNALIGNED)))
                GEN_INVALID("generate: the world is too large for the cell size of grid %u", i);
        } else {
            for (int k = 0; k < 3; ++k) s.loose.origin[k] = origin[k];
            s.loose.cell_size = g.cell_size;
            s.loose.is_3d = (g.flags & AGES_STREAM_GRID_3D) != 0;
        }
    }
    return AGES_OK;
}

struct PlaceJob {
    const GridSetup* grids;
    const CellContent* clusters;
    GridPlacement* placements;
    uint8_t* failed;
};

void AGES_CALL place_range(void* user, uint32_t begin, uint32_t end, uint32_t)
{
    const PlaceJob& job = *static_cast<const PlaceJob*>(user);
    for (uint32_t i = begin; i < end; ++i) {
        const CellContent& c = job.clusters[i];
        job.failed[i] = place_content(job.grids[c.grid], c, &job.placements[i]) ? 0 : 1;
    }
}

uint64_t fnv64(uint64_t h, uint32_t value)  // little-endian bytes
{
    for (int i = 0; i < 4; ++i) {
        h ^= (value >> (8 * i)) & 0xFFu;
        h *= 1099511628211ull;
    }
    return h;
}

// FNV-1a 64 over grid name, level, coords and the sorted layer names.
uint64_t cell_key(const Cell& cell, uint32_t grid_name, const uint32_t* sorted_names, uint32_t name_count)
{
    uint64_t h = fnv64(14695981039346656037ull, grid_name);
    h = fnv64(h, uint32_t(cell.place.level));
    for (int i = 0; i < 3; ++i) h = fnv64(h, uint32_t(cell.place.coord[i]));
    for (uint32_t i = 0; i < name_count; ++i) h = fnv64(h, sorted_names[i]);
    return h;
}

struct OrderedCell {
    uint64_t key;
    uint32_t grid;
    int32_t level;
    uint32_t cell;  // in the cell table
};

// (grid, level descending, key); keys are checked to be unique.
bool cell_order(const OrderedCell& a, const OrderedCell& b)
{
    if (a.grid != b.grid) return a.grid < b.grid;
    if (a.level != b.level) return a.level > b.level;
    return a.key < b.key;
}

bool proxy_order(const Proxy& a, const Proxy& b)
{
    if (a.proxy_cell != b.proxy_cell) return a.proxy_cell < b.proxy_cell;
    if (a.source_cell != b.source_cell) return a.source_cell < b.source_cell;
    return a.layer < b.layer;
}

// Data null = the host is asking for the count.
bool holds(const ages_view& view, uint64_t count) { return count == 0 || (view.data && view.count >= count); }
bool usable(const ages_view& view, size_t element) { return !view.data || view.stride >= element; }

template <class T>
void put(const ages_view& view, uint64_t index, const T& value)
{
    memcpy(static_cast<uint8_t*>(view.data) + index * view.stride, &value, sizeof value);
}

ages_result run(const Host& host, const ages_stream_gen_input& desc, ages_stream_gen_output* out)
{
    GroundSpace space;
    if (!ground_space_init(&space, host.space()))
        GEN_FAIL(AGES_ERR_UNSUPPORTED, "generate: right, forward and up must be signed basis axes");

    if (desc.flags & ~AGES_STREAM_LAYOUT_LAYER_AND) GEN_INVALID("generate: unknown flags 0x%x", desc.flags);
    if (desc.bounds_mode > AGES_STREAM_BOUNDS_MIN_CONTENT)
        GEN_INVALID("generate: unknown bounds mode %u", desc.bounds_mode);

    Input in;
    if (!in.grids.init(desc.grids, kMaxGrids) || !in.layers.init(desc.layers, kMaxLayers) ||
        !in.layer_indices.init(desc.layer_indices, kMaxLayerIndices) || !in.objects.init(desc.objects, kMaxObjects) ||
        !in.references.init(desc.references, kMaxReferences) ||
        !in.proxy_layers.init(desc.proxy_layers, kMaxProxyLayers))
        GEN_INVALID("generate: an input view is too large, has no data or has too small a stride");
    if (!usable(out->cells, sizeof(ages_stream_cell_desc)) || !usable(out->layer_indices, sizeof(uint32_t)) ||
        !usable(out->object_cells, sizeof(uint32_t)) || !usable(out->object_clusters, sizeof(uint32_t)) ||
        !usable(out->proxies, sizeof(ages_stream_proxy_desc)))
        GEN_INVALID("generate: an output view has too small a stride");

    ages_result r = validate(host, in);
    if (r != AGES_OK) return r;

    // Clusters.
    const uint32_t object_count = in.objects.count;
    Array<uint32_t> object_cluster(host, AGES_MEM_TEMP);
    GEN_ALLOC(object_cluster.resize(object_count));
    uint32_t cluster_count = 0;
    GEN_ALLOC(build_reference_clusters(host, object_count, in.references.data, in.references.count,
                                       uint32_t(desc.references.stride), object_cluster.data(), &cluster_count));

    LayerSets sets;
    sets.init(host);
    Array<uint32_t> object_set(host, AGES_MEM_TEMP);
    r = intern_layer_sets(host, in, &sets, &object_set);
    if (r != AGES_OK) return r;

    Array<CellContent> clusters(host, AGES_MEM_TEMP);
    Conflicts conflicts;
    r = merge_clusters(host, in, space, object_cluster, object_set, cluster_count, &clusters, &conflicts);
    if (r != AGES_OK) return r;

    // Placement.
    GridSetup grids[kMaxGrids];
    r = setup_grids(host, in, space, clusters, grids);
    if (r != AGES_OK) return r;

    Array<GridPlacement> placements(host, AGES_MEM_TEMP);
    Array<uint8_t> failed(host, AGES_MEM_TEMP);
    GEN_ALLOC(placements.resize(cluster_count));
    GEN_ALLOC(failed.resize(cluster_count));
    PlaceJob job = {grids, clusters.data(), placements.data(), failed.data()};
    const ages_host_api* api = host.api();
    if (api->parallel_for && cluster_count > kPlaceGrain)
        api->parallel_for(api->user, cluster_count, kPlaceGrain, place_range, &job);
    else
        place_range(&job, 0, cluster_count, 0);

    CellTable cells;
    cells.init(host);
    Array<uint32_t> cluster_cell(host, AGES_MEM_TEMP);
    GEN_ALLOC(cluster_cell.resize(cluster_count));
    for (uint32_t c = 0; c < cluster_count; ++c) {
        if (failed[c]) GEN_INVALID("generate: cluster %u is too large or too far away for grid %u", c, clusters[c].grid);
        GEN_ALLOC(cells.add(grids[clusters[c].grid], clusters[c], placements[c], &cluster_cell[c]));
    }

    // Proxies.
    Array<ProxyRequest> requests(host, AGES_MEM_TEMP);
    for (uint32_t i = 0; i < object_count; ++i) {
        const uint32_t layer = in.objects[i].proxy_layer;
        if (layer != kNone) GEN_ALLOC(requests.push(ProxyRequest{cluster_cell[object_cluster[i]], layer}));
    }
    Array<ProxyLayer> proxy_layers(host, AGES_MEM_TEMP);
    GEN_ALLOC(proxy_layers.resize(in.proxy_layers.count));
    for (uint32_t i = 0; i < in.proxy_layers.count; ++i) {
        const ages_stream_gen_proxy_layer p = in.proxy_layers[i];
        proxy_layers[i] = ProxyLayer{p.grid, p.parent, (p.flags & AGES_STREAM_PROXY_LAYER_SPATIAL) != 0};
    }
    Array<Proxy> proxies(host, AGES_MEM_TEMP);
    r = build_proxies(host, grids, in.grids.count, proxy_layers.data(), in.proxy_layers.count, requests, &cells, &proxies);
    if (r == AGES_ERR_INVALID_ARG)
        GEN_INVALID("generate: proxy grids form a cycle through their layers' parents, or content doesn't fit one");
    if (r != AGES_OK) GEN_FAIL(r, "generate: out of memory");

    // Keys and output order.
    const uint32_t cell_count = cells.size();
    if (cell_count > kMaxCells) GEN_INVALID("generate: more than %u cells", kMaxCells);
    Array<OrderedCell> order(host, AGES_MEM_TEMP);
    Array<uint32_t> names(host, AGES_MEM_TEMP);
    Array<uint64_t> keys(host, AGES_MEM_TEMP);
    GEN_ALLOC(order.resize(cell_count));
    GEN_ALLOC(keys.resize(cell_count));
    uint64_t layer_index_count = 0;
    for (uint32_t i = 0; i < cell_count; ++i) {
        const Cell& cell = cells[i];
        names.clear();
        for (uint32_t k = 0; k < sets.count(cell.set); ++k)
            GEN_ALLOC(names.push(in.layers[sets.layers(cell.set)[k]].name_id));
        std::sort(names.begin(), names.end());
        const uint64_t key = cell_key(cell, in.grids[cell.grid].name_id, names.data(), names.size());
        order[i] = OrderedCell{key, cell.grid, cell.place.level, i};
        keys[i] = key;
        layer_index_count += sets.count(cell.set);
    }
    if (layer_index_count > UINT32_MAX) GEN_INVALID("generate: more than 2^32 layer indices");
    std::sort(keys.begin(), keys.end());
    for (uint32_t i = 1; i < cell_count; ++i)
        if (keys[i] == keys[i - 1])
            GEN_FAIL(AGES_ERR_CORRUPT_DATA, "generate: two cells have the same key; rename a grid or layer");
    std::sort(order.begin(), order.end(), cell_order);

    // Two-call sizing.
    out->cell_count = cell_count;
    out->layer_index_count = layer_index_count;
    out->proxy_count = proxies.size();
    out->cluster_count = cluster_count;
    if (!holds(out->cells, cell_count) || !holds(out->layer_indices, layer_index_count) ||
        !holds(out->proxies, proxies.size()) || !holds(out->object_cells, object_count) ||
        (out->object_clusters.data && out->object_clusters.count < object_count))
        return AGES_ERR_BUFFER_TOO_SMALL;
    conflicts.log(host);

    // Output.
    Array<uint32_t> output_index(host, AGES_MEM_TEMP);  // cell table -> output
    GEN_ALLOC(output_index.resize(cell_count));
    uint32_t layer_at = 0;
    for (uint32_t i = 0; i < cell_count; ++i) {
        const OrderedCell& o = order[i];
        const Cell& cell = cells[o.cell];
        output_index[o.cell] = i;
        ages_stream_cell_desc d = {};
        d.key = o.key;
        d.bounds = host_box(space, cell_streaming_bounds(grids[cell.grid], cell, desc.bounds_mode));
        d.content = host_box(space, cell.content);
        d.grid = cell.grid;
        d.level = cell.place.level;
        for (int k = 0; k < 3; ++k) d.coord[k] = cell.place.coord[k];
        d.layer_first = layer_at;
        d.layer_count = sets.count(cell.set);
        d.priority = cell.priority;
        d.flags = cell.flags;
        put(out->cells, i, d);
        for (uint32_t k = 0; k < d.layer_count; ++k) put(out->layer_indices, layer_at++, sets.layers(cell.set)[k]);
    }

    for (uint32_t i = 0; i < object_count; ++i) {
        put(out->object_cells, i, output_index[cluster_cell[object_cluster[i]]]);
        if (out->object_clusters.data) put(out->object_clusters, i, object_cluster[i]);
    }

    for (Proxy& p : proxies) {
        p.source_cell = output_index[p.source_cell];
        p.proxy_cell = output_index[p.proxy_cell];
    }
    std::sort(proxies.begin(), proxies.end(), proxy_order);
    for (uint32_t i = 0; i < proxies.size(); ++i) {
        ages_stream_proxy_desc d = {};
        d.proxy_cell = proxies[i].proxy_cell;
        d.source_cell = proxies[i].source_cell;
        d.proxy_layer = proxies[i].layer;
        put(out->proxies, i, d);
    }
    return AGES_OK;
}

}  // namespace

ages_result generate(const ages_host_api* api, const ages_stream_gen_input* in, ages_stream_gen_output* out)
{
    if (!api || !api->mem_alloc || !api->mem_free || !api->space || !in || !out) return AGES_ERR_INVALID_ARG;
    const Host host(api);
    if (out->size < sizeof *out || in->size < sizeof *in)
        GEN_INVALID("generate: struct size too small (input %u, output %u)", in->size, out->size);
    if (out->version != 1 || in->version != 1)
        GEN_FAIL(AGES_ERR_VERSION, "generate: struct version %u/%u is not supported", in->version, out->version);
    out->cell_count = out->layer_index_count = out->proxy_count = out->cluster_count = 0;
    return run(host, *in, out);
}

}  // namespace stream
}  // namespace ages
