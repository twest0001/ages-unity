// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob: WAVE (wave sets), WRLD (worlds and exclusions), BODY and FLOT
// (per world, in world id order). Terrain grids and hulls are host assets and
// are not saved; derived data (splines, prepared waves, the tile tree) is
// rebuilt. The blob is untrusted: loaded descs pass the setters' validation.
#include "water_internal.hpp"

namespace ages {
namespace water {

namespace {

constexpr uint32_t kChunkWaves = AGES_FOURCC('W', 'A', 'V', 'E');
constexpr uint32_t kChunkWorlds = AGES_FOURCC('W', 'R', 'L', 'D');
constexpr uint32_t kChunkBodies = AGES_FOURCC('B', 'O', 'D', 'Y');
constexpr uint32_t kChunkFloaters = AGES_FOURCC('F', 'L', 'O', 'T');
constexpr uint32_t kChunkVersion = 1;

#define GET(x)                                                    \
    do {                                                          \
        if (r.get(&(x)) != AGES_OK) return AGES_ERR_CORRUPT_DATA; \
    } while (0)
#define GET_ARRAY(a, n)                                    \
    do {                                                   \
        const ages_result res_ = r.read_array(&(a), (n)); \
        if (res_ != AGES_OK) return res_;                  \
    } while (0)

// A validator's verdict on loaded data: everything but running out of memory is
// a bad blob.
ages_result as_load_error(ages_result r)
{
    return r == AGES_OK || r == AGES_ERR_OUT_OF_MEMORY ? r : AGES_ERR_CORRUPT_DATA;
}

template <class T>
void write_array(BlobWriter& w, const Array<T>& a)
{
    w.write(a.data(), uint64_t(a.size()) * sizeof(T));
}

// ---- save --------------------------------------------------------------------

void save_world(BlobWriter& w, const World& world)
{
    w.put(world.desc);
    const uint32_t has_tree = world.tree ? 1u : 0u;
    w.put(world.has_surface);
    w.put(has_tree);
    w.put(world.surface_desc);
    w.put(world.exclusions.size());
    write_array(w, world.exclusions);
}

void save_body(BlobWriter& w, const Body& b)
{
    const ages_water_body_desc& d = b.desc;
    w.put(d.type);
    w.put(d.priority);
    w.put(d.flags);
    w.put(b.points.size());
    w.put(d.waves.id);
    w.put(d.terrain_id);
    w.put(d.height_offset);
    w.put(d.fixed_depth);
    w.put(d.target_wave_mask_depth);
    w.put(d.ocean_fallback_depth);
    w.put(b.island_counts.size());
    w.put(d.user_id);
    write_array(w, b.points);
    write_array(w, b.island_counts);
    write_array(w, b.island_points);
}

void save_floater(BlobWriter& w, const Floater& f)
{
    w.put(f.desc.mode);
    w.put(f.pontoons.size());
    w.put(f.shapes.size());
    w.put(f.in_water);
    w.put(f.desc.user_id);
    w.put(f.desc.buoyancy);
    write_array(w, f.pontoons);
    write_array(w, f.shapes);
}

// ---- load --------------------------------------------------------------------

ages_result load_waves(ages_plugin_ctx* ctx, BlobReader& r)
{
    ages_result res = ctx->wave_sets.load(r);
    if (res != AGES_OK) return res;
    if (!ctx->wave_data.resize(ctx->wave_sets.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx->wave_sets.size(); ++i) {
        WaveSet* set = ctx->host.create<WaveSet>();
        if (!set) return AGES_ERR_OUT_OF_MEMORY;
        set->waves.init(ctx->host);
        ctx->wave_data[ctx->wave_sets.index_at(i)] = set;
        uint32_t count = 0;
        GET(count);
        if (count < 1 || count > AGES_WATER_MAX_WAVES) return AGES_ERR_CORRUPT_DATA;
        GET_ARRAY(set->waves, count);
        for (uint32_t k = 0; k < count; ++k)
            if (!wave_ok(set->waves[k]) || set->waves[k]._pad0) return AGES_ERR_CORRUPT_DATA;
    }
    return AGES_OK;
}

// `tree_flags` gets one entry per world, in id order.
ages_result load_worlds(ages_plugin_ctx* ctx, BlobReader& r, Array<uint32_t>& tree_flags)
{
    ages_result res = ctx->worlds.load(r);
    if (res != AGES_OK) return res;
    if (!ctx->world_data.resize(ctx->worlds.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) {
        World* w = ctx->host.create<World>();
        if (!w) return AGES_ERR_OUT_OF_MEMORY;
        w->init(ctx->host);
        ctx->world_data[ctx->worlds.index_at(i)] = w;
        uint32_t has_tree = 0, exclusion_count = 0;
        GET(w->desc);
        GET(w->has_surface);
        GET(has_tree);
        GET(w->surface_desc);
        GET(exclusion_count);
        if (w->desc.size != sizeof(ages_water_world_desc) || w->desc.version != AGES_WATER_WORLD_DESC_VERSION ||
            !world_desc_ok(w->desc) || w->has_surface > 1 || has_tree > w->has_surface ||
            exclusion_count > AGES_WATER_MAX_EXCLUSIONS)
            return AGES_ERR_CORRUPT_DATA;
        if (w->has_surface && (w->surface_desc.size != sizeof(ages_water_surface_desc) ||
                               w->surface_desc.version != AGES_WATER_SURFACE_DESC_VERSION ||
                               !surface_desc_ok(w->surface_desc)))
            return AGES_ERR_CORRUPT_DATA;
        GET_ARRAY(w->exclusions, exclusion_count);
        for (uint32_t k = 0; k < exclusion_count; ++k)
            if (!exclusion_ok(w->exclusions[k])) return AGES_ERR_CORRUPT_DATA;
        if (!tree_flags.push(has_tree)) return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result load_body(ages_plugin_ctx* ctx, const World& world, BlobReader& r, Body** out)
{
    ages_water_body_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_WATER_BODY_DESC_VERSION;
    GET(d.type);
    GET(d.priority);
    GET(d.flags);
    GET(d.point_count);
    GET(d.waves.id);
    GET(d.terrain_id);
    GET(d.height_offset);
    GET(d.fixed_depth);
    GET(d.target_wave_mask_depth);
    GET(d.ocean_fallback_depth);
    GET(d.island_count);
    GET(d.user_id);
    if (d.point_count > AGES_WATER_MAX_SPLINE_POINTS || d.island_count > AGES_WATER_MAX_ISLANDS)
        return AGES_ERR_CORRUPT_DATA;

    Array<ages_water_spline_point> points(ctx->host, AGES_MEM_TEMP);
    Array<uint32_t> counts(ctx->host, AGES_MEM_TEMP);
    Array<ages_vec3> vertices(ctx->host, AGES_MEM_TEMP);
    GET_ARRAY(points, d.point_count);
    GET_ARRAY(counts, d.island_count);
    uint32_t total = 0;
    for (uint32_t i = 0; i < counts.size(); ++i) {
        if (counts[i] > AGES_WATER_MAX_ISLAND_POINTS) return AGES_ERR_CORRUPT_DATA;
        total += counts[i];
    }
    GET_ARRAY(vertices, total);
    ages_water_island islands[AGES_WATER_MAX_ISLANDS] = {};
    for (uint32_t i = 0, at = 0; i < counts.size(); at += counts[i++]) {
        islands[i].points = vertices.data() + at;
        islands[i].count = counts[i];
    }
    d.points = points.data();
    d.islands = d.island_count ? islands : nullptr;
    return as_load_error(body_make(ctx, world, d, out));
}

ages_result load_bodies(ages_plugin_ctx* ctx, BlobReader& r)
{
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) {
        World& w = *ctx->world_data[ctx->worlds.index_at(i)];
        ages_result res = w.bodies.load(r);
        if (res != AGES_OK) return res;
        if (!w.body_data.resize(w.bodies.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t k = 0; k < w.bodies.size(); ++k) {
            res = load_body(ctx, w, r, &w.body_data[w.bodies.index_at(k)]);
            if (res != AGES_OK) return res;
        }
        bodies_reindex(w);
    }
    return AGES_OK;
}

ages_result load_floater(ages_plugin_ctx* ctx, BlobReader& r, Floater** out)
{
    ages_water_floater_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_WATER_FLOATER_DESC_VERSION;
    uint32_t in_water = 0;
    GET(d.mode);
    GET(d.pontoon_count);
    GET(d.shape_count);
    GET(in_water);
    GET(d.user_id);
    GET(d.buoyancy);
    if (d.pontoon_count > AGES_WATER_MAX_PONTOONS || d.shape_count > AGES_WATER_MAX_SHAPES)
        return AGES_ERR_CORRUPT_DATA;
    Array<ages_water_pontoon> pontoons(ctx->host, AGES_MEM_TEMP);
    Array<ages_water_shape> shapes(ctx->host, AGES_MEM_TEMP);
    GET_ARRAY(pontoons, d.pontoon_count);
    GET_ARRAY(shapes, d.shape_count);
    d.pontoons = pontoons.data();
    d.shapes = shapes.data();
    const ages_result res = as_load_error(floater_make(ctx, d, out));
    if (res == AGES_OK) (*out)->in_water = in_water;
    return res;
}

ages_result load_floaters(ages_plugin_ctx* ctx, BlobReader& r)
{
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) {
        World& w = *ctx->world_data[ctx->worlds.index_at(i)];
        ages_result res = w.floaters.load(r);
        if (res != AGES_OK) return res;
        if (!w.floater_data.resize(w.floaters.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t k = 0; k < w.floaters.size(); ++k) {
            res = load_floater(ctx, r, &w.floater_data[w.floaters.index_at(k)]);
            if (res != AGES_OK) return res;
        }
    }
    return AGES_OK;
}

ages_result load_all(ages_plugin_ctx* ctx, BlobReader& r)
{
    static const uint32_t kOrder[] = {kChunkWaves, kChunkWorlds, kChunkBodies, kChunkFloaters};
    Array<uint32_t> tree_flags(ctx->host, AGES_MEM_TEMP);
    uint32_t at = 0;
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        if (at >= 4 || chunk.tag != kOrder[at]) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) return AGES_ERR_CORRUPT_DATA;
            continue;
        }
        if (chunk.version != kChunkVersion) return AGES_ERR_CORRUPT_DATA;
        const ages_result res = at == 0   ? load_waves(ctx, r)
                                : at == 1 ? load_worlds(ctx, r, tree_flags)
                                : at == 2 ? load_bodies(ctx, r)
                                          : load_floaters(ctx, r);
        if (res != AGES_OK) return res;
        if (r.remaining()) return AGES_ERR_CORRUPT_DATA;
        ++at;
    }
    if (at != 4) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) {
        if (!tree_flags[i]) continue;
        World& w = *ctx->world_data[ctx->worlds.index_at(i)];
        const ages_result res = surface_rebuild(ctx, w, w.surface_desc);
        if (res != AGES_OK) return res;
    }
    return AGES_OK;
}

} // namespace

void state_clear(ages_plugin_ctx* ctx)
{
    // Worlds first: bodies hold references to wave sets.
    for (uint32_t i = 0; i < ctx->world_data.size(); ++i) world_free(ctx, ctx->world_data[i]);
    ctx->world_data.clear();
    ctx->worlds.clear();
    for (uint32_t i = 0; i < ctx->wave_data.size(); ++i) ctx->host.destroy(ctx->wave_data[i]);
    ctx->wave_data.clear();
    ctx->wave_sets.clear();
}

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, "water", AGES_WATER_STATE_SCHEMA);

    w.begin_chunk(kChunkWaves, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->wave_sets.save(w);
    for (uint32_t i = 0; i < ctx->wave_sets.size(); ++i) {
        const WaveSet& set = *ctx->wave_data[ctx->wave_sets.index_at(i)];
        w.put(set.waves.size());
        write_array(w, set.waves);
    }
    w.end_chunk();

    w.begin_chunk(kChunkWorlds, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->worlds.save(w);
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) save_world(w, *ctx->world_data[ctx->worlds.index_at(i)]);
    w.end_chunk();

    w.begin_chunk(kChunkBodies, kChunkVersion, AGES_CHUNK_REQUIRED);
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) {
        const World& world = *ctx->world_data[ctx->worlds.index_at(i)];
        world.bodies.save(w);
        for (uint32_t k = 0; k < world.bodies.size(); ++k) save_body(w, *world.body_data[world.bodies.index_at(k)]);
    }
    w.end_chunk();

    w.begin_chunk(kChunkFloaters, kChunkVersion, AGES_CHUNK_REQUIRED);
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) {
        const World& world = *ctx->world_data[ctx->worlds.index_at(i)];
        world.floaters.save(w);
        for (uint32_t k = 0; k < world.floaters.size(); ++k)
            save_floater(w, *world.floater_data[world.floaters.index_at(k)]);
    }
    w.end_chunk();
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->worlds.size() || ctx->wave_sets.size()) return AGES_ERR_STATE;
    BlobReader r;
    ages_result res = r.open(blob, blob_size, "water");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_WATER_STATE_SCHEMA) return AGES_ERR_VERSION;
    state_clear(ctx);
    res = load_all(ctx, r);
    if (res != AGES_OK) state_clear(ctx); // leave the context valid and empty
    return res;
}

} // namespace water
} // namespace ages
