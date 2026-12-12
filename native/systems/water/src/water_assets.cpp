// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Wave sets (state) and the host-registered assets: terrain height grids and
// convex hulls.
#include "water_internal.hpp"

namespace ages {
namespace water {

namespace {

bool range_ok(float v, float lo, float hi) { return finite(v) && v >= lo && v <= hi; }

bool wave_gen_ok(const ages_water_wave_gen& g)
{
    return g.num_waves >= 1 && g.num_waves <= AGES_WATER_MAX_WAVES && range_ok(g.randomness, 0.0f, 1e3f) &&
           range_ok(g.min_wavelength_m, 1e-3f, 1e5f) && range_ok(g.max_wavelength_m, g.min_wavelength_m, 1e5f) &&
           range_ok(g.wavelength_falloff, 0.0f, 100.0f) && range_ok(g.min_amplitude_m, 0.0f, 1e3f) &&
           range_ok(g.max_amplitude_m, g.min_amplitude_m, 1e3f) && range_ok(g.amplitude_falloff, 0.0f, 100.0f) &&
           range_ok(g.wind_angle_rad, -1e3f, 1e3f) && range_ok(g.direction_spread_rad, 0.0f, 1e3f) &&
           range_ok(g.small_steepness, 0.0f, 1.0f) && range_ok(g.large_steepness, 0.0f, 1.0f) &&
           range_ok(g.steepness_falloff, 0.0f, 100.0f);
}

Terrain** terrain_slot(ages_plugin_ctx* ctx, uint64_t id)
{
    for (uint32_t i = 0; i < ctx->terrains.size(); ++i)
        if (ctx->terrains[i]->id == id) return &ctx->terrains[i];
    return nullptr;
}

// Position of `id` in the sorted hull list.
uint32_t hull_lower_bound(const ages_plugin_ctx* ctx, uint64_t id)
{
    uint32_t lo = 0, hi = ctx->hulls.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (ctx->hulls[mid]->id < id) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

// Checks faces and builds the edge list: a closed hull uses every directed edge
// once and its reverse once.
ages_result hull_fill(Hull& h, const ages_water_hull_desc& d)
{
    if (d.vertex_count < 4 || d.vertex_count > AGES_WATER_MAX_HULL_VERTICES || d.face_count < 4 ||
        d.face_count > 2 * AGES_WATER_MAX_HULL_EDGES / 3 || !d.vertices || !d.face_vertex_counts || !d.face_indices)
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < d.vertex_count; ++i)
        if (!finite(d.vertices[i])) return AGES_ERR_INVALID_ARG;
    uint32_t total = 0;
    for (uint32_t f = 0; f < d.face_count; ++f) {
        const uint32_t n = d.face_vertex_counts[f];
        if (n < 3 || n > AGES_WATER_MAX_FACE_VERTICES) return AGES_ERR_INVALID_ARG;
        total += n;
    }
    if (total > 2 * AGES_WATER_MAX_HULL_EDGES) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < total; ++i)
        if (d.face_indices[i] >= d.vertex_count) return AGES_ERR_INVALID_ARG;

    if (!h.vertices.append(d.vertices, d.vertex_count) || !h.face_vertex_counts.append(d.face_vertex_counts, d.face_count) ||
        !h.face_indices.append(d.face_indices, total))
        return AGES_ERR_OUT_OF_MEMORY;

    uint8_t directed[AGES_WATER_MAX_HULL_VERTICES][AGES_WATER_MAX_HULL_VERTICES];
    memset(directed, 0, sizeof(directed));
    uint32_t at = 0;
    for (uint32_t f = 0; f < d.face_count; ++f) {
        const uint32_t n = d.face_vertex_counts[f];
        for (uint32_t k = 0; k < n; ++k) {
            const uint32_t a = d.face_indices[at + k], b = d.face_indices[at + (k + 1) % n];
            if (a == b || directed[a][b]) return AGES_ERR_INVALID_ARG;
            directed[a][b] = 1;
        }
        at += n;
    }
    for (uint32_t a = 0; a < d.vertex_count; ++a)
        for (uint32_t b = a + 1; b < d.vertex_count; ++b) {
            if (directed[a][b] != directed[b][a]) return AGES_ERR_INVALID_ARG; // open hull
            if (directed[a][b] && (!h.edges.push(a) || !h.edges.push(b))) return AGES_ERR_OUT_OF_MEMORY;
        }
    return h.edges.size() / 2 <= AGES_WATER_MAX_HULL_EDGES ? AGES_OK : AGES_ERR_INVALID_ARG;
}

} // namespace

bool wave_ok(const ages_water_wave& w)
{
    const float len_sq = w.dir_x * w.dir_x + w.dir_y * w.dir_y;
    return finite(len_sq) && len_sq > 0.98f && len_sq < 1.02f && range_ok(w.wavelength_m, 1e-3f, 1e5f) &&
           range_ok(w.amplitude_m, 0.0f, 1e3f) && range_ok(w.steepness, 0.0f, 1.0f);
}

WaveSet* find_waves(ages_plugin_ctx* ctx, ages_water_waves id)
{
    return ctx->wave_sets.valid(id.id) ? ctx->wave_data[HandlePool::index(id.id)] : nullptr;
}

const Terrain* find_terrain(const ages_plugin_ctx* ctx, uint64_t id)
{
    for (uint32_t i = 0; i < ctx->terrains.size(); ++i)
        if (ctx->terrains[i]->id == id) return ctx->terrains[i];
    return nullptr;
}

bool find_hull(const void* self, uint64_t id, HullView& out)
{
    const ages_plugin_ctx* ctx = static_cast<const ages_plugin_ctx*>(self);
    const uint32_t at = hull_lower_bound(ctx, id);
    if (at >= ctx->hulls.size() || ctx->hulls[at]->id != id) return false;
    const Hull& h = *ctx->hulls[at];
    out.vertices = h.vertices.data();
    out.vertex_count = h.vertices.size();
    out.face_vertex_counts = h.face_vertex_counts.data();
    out.face_indices = h.face_indices.data();
    out.face_count = h.face_vertex_counts.size();
    out.edges = h.edges.data();
    out.edge_count = h.edges.size() / 2;
    return true;
}

bool terrain_height(const Terrain& t, const Frame& frame, const ages_vec3& position, float& out)
{
    const ages_vec3 rel = dmath::sub(position, t.origin);
    const float c = dmath::dot(rel, frame.right) / t.spacing;
    const float r = dmath::dot(rel, frame.forward) / t.spacing;
    if (!(c >= 0.0f && r >= 0.0f && c <= float(t.columns - 1) && r <= float(t.rows - 1))) return false;
    uint32_t ci = uint32_t(c), ri = uint32_t(r);
    if (ci > t.columns - 2) ci = t.columns - 2;
    if (ri > t.rows - 2) ri = t.rows - 2;
    const float fc = c - float(ci), fr = r - float(ri);
    const float* row = t.heights.data() + size_t(ri) * t.columns + ci;
    const float a = row[0] + (row[1] - row[0]) * fc;
    const float b = row[t.columns] + (row[t.columns + 1] - row[t.columns]) * fc;
    out = a + (b - a) * fr;
    return true;
}

ages_result waves_add(ages_plugin_ctx* ctx, const ages_water_wave* waves, uint32_t count, ages_water_waves* out)
{
    if (ctx->wave_sets.size() >= AGES_WATER_MAX_WAVE_SETS) return AGES_ERR_STATE;
    WaveSet* set = ctx->host.create<WaveSet>();
    if (!set) return AGES_ERR_OUT_OF_MEMORY;
    set->waves.init(ctx->host);
    if (!set->waves.append(waves, count)) {
        ctx->host.destroy(set);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t i = 0; i < count; ++i) set->waves[i]._pad0 = 0;
    const uint64_t id = ctx->wave_sets.alloc();
    const uint32_t index = id ? HandlePool::index(id) : 0;
    if (id == AGES_NULL_ID || (index >= ctx->wave_data.size() && !ctx->wave_data.resize(index + 1))) {
        if (id) ctx->wave_sets.free(id);
        ctx->host.destroy(set);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->wave_data[index] = set;
    out->id = id;
    return AGES_OK;
}

void release_assets(ages_plugin_ctx* ctx)
{
    for (uint32_t i = 0; i < ctx->terrains.size(); ++i) ctx->host.destroy(ctx->terrains[i]);
    for (uint32_t i = 0; i < ctx->hulls.size(); ++i) ctx->host.destroy(ctx->hulls[i]);
    ctx->terrains.clear();
    ctx->hulls.clear();
}

ages_result AGES_CALL waves_create_generated(ages_plugin_ctx* ctx, const ages_water_wave_gen* gen, ages_water_waves* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    const ages_result r = check_struct(gen, AGES_WATER_WAVE_GEN_VERSION);
    if (r != AGES_OK) return r;
    if (!wave_gen_ok(*gen)) return AGES_ERR_INVALID_ARG;
    ages_water_wave waves[AGES_WATER_MAX_WAVES];
    memset(waves, 0, sizeof(waves));
    generate_waves(*gen, waves);
    for (uint32_t i = 0; i < gen->num_waves; ++i)
        if (!wave_ok(waves[i])) return AGES_ERR_INTERNAL;
    return waves_add(ctx, waves, gen->num_waves, out);
}

ages_result AGES_CALL waves_create_explicit(ages_plugin_ctx* ctx, const ages_water_wave* waves, uint32_t count,
                                            ages_water_waves* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (!waves || count == 0 || count > AGES_WATER_MAX_WAVES) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i)
        if (!wave_ok(waves[i])) return AGES_ERR_INVALID_ARG;
    return waves_add(ctx, waves, count, out);
}

ages_result AGES_CALL waves_destroy(ages_plugin_ctx* ctx, ages_water_waves waves)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    WaveSet* set = find_waves(ctx, waves);
    if (!set) return AGES_ERR_INVALID_HANDLE;
    if (set->users) return AGES_ERR_STATE;
    ctx->wave_data[HandlePool::index(waves.id)] = nullptr;
    ctx->wave_sets.free(waves.id);
    ctx->host.destroy(set);
    return AGES_OK;
}

ages_result AGES_CALL waves_get(ages_plugin_ctx* ctx, ages_water_waves waves, ages_water_wave* out, uint32_t capacity,
                                uint32_t* count)
{
    if (!ctx || !count || (!out && capacity)) return AGES_ERR_INVALID_ARG;
    const WaveSet* set = find_waves(ctx, waves);
    if (!set) return AGES_ERR_INVALID_HANDLE;
    *count = set->waves.size();
    if (capacity < set->waves.size()) return AGES_ERR_BUFFER_TOO_SMALL;
    if (set->waves.size()) memcpy(out, set->waves.data(), set->waves.size() * sizeof(*out));
    return AGES_OK;
}

ages_result AGES_CALL terrain_register(ages_plugin_ctx* ctx, uint64_t terrain_id, const ages_water_terrain_desc* desc)
{
    if (!ctx || !terrain_id) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_struct(desc, AGES_WATER_TERRAIN_DESC_VERSION);
    if (r != AGES_OK) return r;
    if (desc->columns < 2 || desc->rows < 2 || desc->columns > AGES_WATER_MAX_TERRAIN_SIDE ||
        desc->rows > AGES_WATER_MAX_TERRAIN_SIDE || !desc->heights || !finite(desc->origin) || !finite(desc->spacing) ||
        !(desc->spacing > 0.0f))
        return AGES_ERR_INVALID_ARG;
    const uint32_t n = desc->columns * desc->rows;
    for (uint32_t i = 0; i < n; ++i)
        if (!finite(desc->heights[i])) return AGES_ERR_INVALID_ARG;
    Terrain** slot = terrain_slot(ctx, terrain_id);
    if (!slot && ctx->terrains.size() >= AGES_WATER_MAX_TERRAINS) return AGES_ERR_STATE;
    Terrain* t = ctx->host.create<Terrain>();
    if (!t) return AGES_ERR_OUT_OF_MEMORY;
    t->heights.init(ctx->host, AGES_MEM_ASSET);
    t->id = terrain_id;
    t->columns = desc->columns;
    t->rows = desc->rows;
    t->origin = desc->origin;
    t->spacing = desc->spacing;
    if (!t->heights.append(desc->heights, n) || (!slot && !ctx->terrains.push(t))) {
        ctx->host.destroy(t);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    if (slot) {
        ctx->host.destroy(*slot);
        *slot = t;
    }
    return AGES_OK;
}

ages_result AGES_CALL terrain_unregister(ages_plugin_ctx* ctx, uint64_t terrain_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Terrain** slot = terrain_slot(ctx, terrain_id);
    if (!slot) return AGES_ERR_NOT_FOUND;
    ctx->host.destroy(*slot);
    ctx->terrains.remove_swap(uint32_t(slot - ctx->terrains.data()));
    return AGES_OK;
}

ages_result AGES_CALL hull_register(ages_plugin_ctx* ctx, uint64_t hull_id, const ages_water_hull_desc* desc)
{
    if (!ctx || !hull_id) return AGES_ERR_INVALID_ARG;
    ages_result r = check_struct(desc, AGES_WATER_HULL_DESC_VERSION);
    if (r != AGES_OK) return r;
    const uint32_t at = hull_lower_bound(ctx, hull_id);
    const bool exists = at < ctx->hulls.size() && ctx->hulls[at]->id == hull_id;
    if (!exists && ctx->hulls.size() >= AGES_WATER_MAX_HULLS) return AGES_ERR_STATE;
    Hull* h = ctx->host.create<Hull>();
    if (!h) return AGES_ERR_OUT_OF_MEMORY;
    h->id = hull_id;
    h->vertices.init(ctx->host, AGES_MEM_ASSET);
    h->face_vertex_counts.init(ctx->host, AGES_MEM_ASSET);
    h->face_indices.init(ctx->host, AGES_MEM_ASSET);
    h->edges.init(ctx->host, AGES_MEM_ASSET);
    r = hull_fill(*h, *desc);
    if (r == AGES_OK && !exists && !ctx->hulls.insert(at, h)) r = AGES_ERR_OUT_OF_MEMORY;
    if (r != AGES_OK) {
        ctx->host.destroy(h);
        return r;
    }
    if (exists) {
        ctx->host.destroy(ctx->hulls[at]);
        ctx->hulls[at] = h;
    }
    return AGES_OK;
}

ages_result AGES_CALL hull_unregister(ages_plugin_ctx* ctx, uint64_t hull_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const uint32_t at = hull_lower_bound(ctx, hull_id);
    if (at >= ctx->hulls.size() || ctx->hulls[at]->id != hull_id) return AGES_ERR_NOT_FOUND;
    ctx->host.destroy(ctx->hulls[at]);
    ctx->hulls.remove_at(at);
    return AGES_OK;
}

} // namespace water
} // namespace ages
