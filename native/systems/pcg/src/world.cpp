// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Worlds and host sources: copies, revisions, bounds and dirty regions.
#include "src/internal.hpp"

namespace ages {
namespace pcg {
namespace {

constexpr uint32_t kTile = 64;
constexpr uint32_t kMaxSamples = 1u << 15;

uint32_t source_lower_bound(const World* w, uint64_t id)
{
    uint32_t lo = 0, hi = w->sources.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (w->sources[mid]->id < id) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

bool axis_aligned(ages_vec3 a)
{
    const float x = fabsf(a.x), y = fabsf(a.y), z = fabsf(a.z);
    const auto one = [](float v) { return fabsf(v - 1.0f) < 1e-4f; };
    const auto zero = [](float v) { return v < 1e-4f; };
    return (one(x) && zero(y) && zero(z)) || (zero(x) && one(y) && zero(z)) || (zero(x) && zero(y) && one(z));
}

bool view_ok(const ages_cview& v, uint64_t count, uint32_t element)
{
    return v.data && v.count == count && (v.stride == 0 || v.stride >= element);
}
const uint8_t* element(const ages_cview& v, uint64_t i, uint32_t element_size)
{
    return static_cast<const uint8_t*>(v.data) + i * (v.stride ? v.stride : element_size);
}

// Everything about a heightfield descriptor that the tile pass reads. The kind's
// constructor validates the rest.
bool heightfield_ok(const ages_pcg_heightfield_desc& d)
{
    if (d.size < sizeof d || d.version != AGES_PCG_HEIGHTFIELD_DESC_VERSION) return false;
    if (d.samples_x < 2 || d.samples_y < 2 || d.samples_x > kMaxSamples || d.samples_y > kMaxSamples) return false;
    const uint64_t n = uint64_t(d.samples_x) * d.samples_y;
    if (!view_ok(d.heights, n, 4) || (d.normals.data && !view_ok(d.normals, n, 12))) return false;
    if (d.layer_count > 64 || (d.layer_count && !d.layers)) return false;
    for (uint32_t i = 0; i < d.layer_count; ++i) {
        const int32_t f = d.layers[i].format;
        if (f != AGES_PCG_HF_LAYER_U8 && f != AGES_PCG_HF_LAYER_F32) return false;
        if (!view_ok(d.layers[i].weights, n, f == AGES_PCG_HF_LAYER_U8 ? 1 : 4)) return false;
    }
    return __builtin_isfinite(d.spacing_x) && __builtin_isfinite(d.spacing_y) && __builtin_isfinite(d.height_scale);
}

bool tile_hashes(const ages_pcg_heightfield_desc& d, Source* s)
{
    const uint32_t cols = (d.samples_x + kTile - 1) / kTile;
    const uint32_t rows = (d.samples_y + kTile - 1) / kTile;
    if (!s->tiles.resize(cols * rows)) return false;
    s->tile_cols = cols;
    s->tile_rows = rows;
    Hasher layout;
    layout.u32(d.samples_x);
    layout.u32(d.samples_y);
    layout.f64(d.spacing_x);
    layout.f64(d.spacing_y);
    layout.f64(d.height_scale);
    layout.u32(d.normals.data ? 1u : 0u);
    layout.u32(d.layer_count);
    for (uint32_t i = 0; i < d.layer_count; ++i) {
        layout.u32(d.layers[i].name_id);
        layout.i32(d.layers[i].format);
    }
    s->layout = layout.value();

    float lo = 1e30f, hi = -1e30f;
    for (uint32_t ty = 0; ty < rows; ++ty) {
        for (uint32_t tx = 0; tx < cols; ++tx) {
            Hasher h;
            const uint32_t x0 = tx * kTile, x1 = x0 + kTile < d.samples_x ? x0 + kTile : d.samples_x;
            const uint32_t y0 = ty * kTile, y1 = y0 + kTile < d.samples_y ? y0 + kTile : d.samples_y;
            for (uint32_t j = y0; j < y1; ++j) {
                for (uint32_t i = x0; i < x1; ++i) {
                    const uint64_t at = uint64_t(j) * d.samples_x + i;
                    float v;
                    memcpy(&v, element(d.heights, at, 4), 4);
                    const float height = v * float(d.height_scale);
                    if (height < lo) lo = height;
                    if (height > hi) hi = height;
                    uint32_t bits;
                    memcpy(&bits, &v, 4);
                    h.u32(bits);
                    if (d.normals.data) h.bytes(element(d.normals, at, 12), 12);
                    for (uint32_t l = 0; l < d.layer_count; ++l) {
                        const uint32_t size = d.layers[l].format == AGES_PCG_HF_LAYER_U8 ? 1u : 4u;
                        uint32_t weight = 0;
                        memcpy(&weight, element(d.layers[l].weights, at, size), size);
                        h.u32(weight);
                    }
                }
            }
            s->tiles[ty * cols + tx] = h.value();
        }
    }
    s->height_min = lo <= hi ? lo : 0.0f;
    s->height_max = lo <= hi ? hi : 0.0f;
    return true;
}

// World box of the heightfield samples [x0, x1] x [y0, y1] over a height range.
dbox footprint(const World* w, const ages_pcg_heightfield_desc& d, const ages_pcg_dtransform& t, double x0, double x1,
               double y0, double y1, double h0, double h1)
{
    const dvec3 right = widen(w->space.right), forward = widen(w->space.forward), up = widen(w->space.up);
    dbox local = empty_box();
    for (int c = 0; c < 8; ++c) {
        const dvec3 p = add(add(scale(right, (c & 1 ? x1 : x0) * d.spacing_x), scale(forward, (c & 2 ? y1 : y0) * d.spacing_y)),
                            scale(up, c & 4 ? h1 : h0));
        local = box_union(local, dbox{p, p});
    }
    return transform_box(t, local);
}

// The region of the world a heightfield update changed.
dbox changed_tiles(const World* w, const ages_pcg_heightfield_desc& d, const Source* before, const Source* after)
{
    const double h0 = before->height_min < after->height_min ? before->height_min : after->height_min;
    const double h1 = before->height_max > after->height_max ? before->height_max : after->height_max;
    dbox out = empty_box();
    for (uint32_t ty = 0; ty < after->tile_rows; ++ty) {
        for (uint32_t tx = 0; tx < after->tile_cols; ++tx) {
            const uint32_t i = ty * after->tile_cols + tx;
            if (before->tiles[i] == after->tiles[i]) continue;
            // One sample beyond the tile: bilinear lookups reach into it.
            const double x0 = tx * kTile > 0 ? double(tx * kTile) - 1 : 0;
            const double y0 = ty * kTile > 0 ? double(ty * kTile) - 1 : 0;
            const double x1 = (tx + 1) * kTile < d.samples_x ? double((tx + 1) * kTile) : double(d.samples_x - 1);
            const double y1 = (ty + 1) * kTile < d.samples_y ? double((ty + 1) * kTile) : double(d.samples_y - 1);
            out = box_union(out, footprint(w, d, after->transform, x0, x1, y0, y1, h0, h1));
        }
    }
    return out;
}

dbox everywhere()
{
    return dbox{{-kFarAway, -kFarAway, -kFarAway}, {kFarAway, kFarAway, kFarAway}};
}

ages_result construct(ages_plugin_ctx* ctx, const SourceBuild& build, int32_t kind, const void* desc, Data** out)
{
    const DataRegistry& r = ctx->data;
    switch (kind) {
    case AGES_PCG_SOURCE_HEIGHTFIELD:
        return r.heightfield ? r.heightfield(build, *static_cast<const ages_pcg_heightfield_desc*>(desc), out)
                             : AGES_ERR_UNSUPPORTED;
    case AGES_PCG_SOURCE_SPLINE:
        return r.spline ? r.spline(build, *static_cast<const ages_pcg_spline_desc*>(desc), out) : AGES_ERR_UNSUPPORTED;
    case AGES_PCG_SOURCE_VOLUME:
        return r.volume ? r.volume(build, *static_cast<const ages_pcg_volume_desc*>(desc), out) : AGES_ERR_UNSUPPORTED;
    case AGES_PCG_SOURCE_MESH:
        return r.mesh ? r.mesh(build, *static_cast<const ages_pcg_mesh_desc*>(desc), out) : AGES_ERR_UNSUPPORTED;
    case AGES_PCG_SOURCE_POINTS:
        return r.points ? r.points(build, *static_cast<const ages_pcg_points_desc*>(desc), out) : AGES_ERR_UNSUPPORTED;
    case AGES_PCG_SOURCE_PARAMS:
        return r.params ? r.params(build, *static_cast<const ages_pcg_params_desc*>(desc), out) : AGES_ERR_UNSUPPORTED;
    default: return AGES_ERR_INVALID_ARG;
    }
}

// Every kind descriptor starts with size and version.
bool kind_header_ok(int32_t kind, const void* desc)
{
    static const uint32_t sizes[7] = {0,
                                      sizeof(ages_pcg_heightfield_desc),
                                      sizeof(ages_pcg_spline_desc),
                                      sizeof(ages_pcg_volume_desc),
                                      sizeof(ages_pcg_mesh_desc),
                                      sizeof(ages_pcg_points_desc),
                                      sizeof(ages_pcg_params_desc)};
    uint32_t header[2];
    memcpy(header, desc, sizeof header);
    return header[0] >= sizes[kind] && header[1] == 1u;
}

bool same_tags(const TagList& a, const TagList& b)
{
    return a.count == b.count && memcmp(a.ids, b.ids, a.count * sizeof(uint32_t)) == 0;
}

}  // namespace

uint32_t source_data_mask(int32_t kind)
{
    switch (kind) {
    case AGES_PCG_SOURCE_HEIGHTFIELD: return AGES_PCG_DATA_HEIGHTFIELD;
    case AGES_PCG_SOURCE_SPLINE: return AGES_PCG_DATA_SPLINE;
    case AGES_PCG_SOURCE_VOLUME: return AGES_PCG_DATA_VOLUME;
    case AGES_PCG_SOURCE_MESH: return AGES_PCG_DATA_MESH;
    case AGES_PCG_SOURCE_POINTS: return AGES_PCG_DATA_POINT;
    case AGES_PCG_SOURCE_PARAMS: return AGES_PCG_DATA_PARAM;
    default: return 0;
    }
}

World* find_world(ages_plugin_ctx* ctx, ages_pcg_world h)
{
    if (!ctx || !ctx->world_pool.valid(h.id)) return nullptr;
    return ctx->worlds[HandlePool::index(h.id)];
}

World* world_new(ages_plugin_ctx* ctx, const ages_pcg_world_desc& desc)
{
    World* w = ctx->host.create<World>(ctx->host);
    if (!w) return nullptr;
    w->desc = desc;
    w->space = *ctx->host.api()->space;
    const double mpu = w->space.meters_per_unit > 0 ? double(w->space.meters_per_unit) : 1.0;
    w->seed_quantum = desc.seed_quantum > 0 ? desc.seed_quantum : 0.01 / mpu;
    w->cache.budget = desc.cache_budget_bytes ? desc.cache_budget_bytes : (256ull << 20);
    return w;
}

ages_result world_create(ages_plugin_ctx* ctx, const ages_pcg_world_desc* desc, ages_pcg_world* out)
{
    if (!ctx || !desc || !out || desc->size < sizeof *desc) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->version != AGES_PCG_WORLD_DESC_VERSION) return AGES_ERR_VERSION;
    if (!(desc->seed_quantum >= 0) || !__builtin_isfinite(desc->seed_quantum)) return AGES_ERR_INVALID_ARG;
    const ages_space& space = *ctx->host.api()->space;
    if (!axis_aligned(space.up) || !axis_aligned(space.right) || !axis_aligned(space.forward)) {
        ctx->host.logf(AGES_LOG_ERROR, kSystem, "host axes must be aligned with x, y and z");
        return AGES_ERR_UNSUPPORTED;
    }
    const uint64_t handle = ctx->world_pool.alloc();
    if (!handle) return AGES_ERR_OUT_OF_MEMORY;
    World* w = world_new(ctx, *desc);
    const uint32_t index = HandlePool::index(handle);
    if (!w || (ctx->worlds.size() <= index && !ctx->worlds.resize(index + 1))) {
        ctx->host.destroy(w);
        ctx->world_pool.free(handle);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    w->handle = handle;
    ctx->worlds[index] = w;
    out->id = handle;
    return AGES_OK;
}

void source_free(World* w, Source* s)
{
    if (!s) return;
    if (s->data) data_release(s->data, w->host);
    w->host.destroy(s);
}

void world_free(ages_plugin_ctx* ctx, World* w)
{
    w->wave_open = 0;  // nothing may run concurrently with world_destroy
    while (w->generators.size()) generator_free(ctx, w->generators.back());
    for (CellRun* run : w->graveyard) run_free(w, run);
    w->graveyard.clear();
    for (BatchRec* b : w->batches) {
        spawn_release(b->block);
        w->host.destroy(b);
    }
    w->batches.clear();
    w->cache.clear();
    for (Source* s : w->sources) source_free(w, s);
    w->sources.clear();
    free_scratch(w);
    const ages::Host host = w->host;
    host.destroy(w);
}

ages_result world_destroy(ages_plugin_ctx* ctx, ages_pcg_world h)
{
    World* w = find_world(ctx, h);
    if (!w) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    world_free(ctx, w);
    ctx->worlds[HandlePool::index(h.id)] = nullptr;
    ctx->world_pool.free(h.id);
    return AGES_OK;
}

Source* find_source(World* w, uint64_t id)
{
    const uint32_t at = source_lower_bound(w, id);
    return at < w->sources.size() && w->sources[at]->id == id ? w->sources[at] : nullptr;
}

ages_result source_set(ages_plugin_ctx* ctx, ages_pcg_world h, const ages_pcg_source_desc* desc)
{
    World* w = find_world(ctx, h);
    if (!w) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    if (!desc || desc->size < sizeof *desc || !desc->kind_desc || !desc->source_id) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_PCG_SOURCE_DESC_VERSION) return AGES_ERR_VERSION;
    if (desc->kind < AGES_PCG_SOURCE_HEIGHTFIELD || desc->kind > AGES_PCG_SOURCE_PARAMS ||
        desc->tag_count > AGES_PCG_MAX_SOURCE_TAGS || !finite_transform(desc->transform))
        return AGES_ERR_INVALID_ARG;
    if (!kind_header_ok(desc->kind, desc->kind_desc)) return AGES_ERR_INVALID_ARG;
    if (desc->dirty_hint && !box_finite(*desc->dirty_hint)) return AGES_ERR_INVALID_ARG;

    Source* old = find_source(w, desc->source_id);
    if (old && old->data && old->revision == desc->revision && old->kind == desc->kind) return AGES_OK;
    // After a state load the data comes back with the revision it had: not a change.
    const bool restore = old && !old->data && old->revision == desc->revision && old->kind == desc->kind;
    if (!old && w->sources.size() >= AGES_PCG_MAX_SOURCES) return AGES_ERR_STATE;

    Source* s = w->host.create<Source>(w->host);
    if (!s || !w->sources.reserve(w->sources.size() + 1)) {
        w->host.destroy(s);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    s->id = desc->source_id;
    s->revision = desc->revision;
    s->kind = desc->kind;
    s->transform = desc->transform;
    for (uint32_t i = 0; i < desc->tag_count; ++i) s->tags.add(desc->tags[i]);

    const ages_pcg_heightfield_desc* hf = nullptr;
    if (s->kind == AGES_PCG_SOURCE_HEIGHTFIELD) {
        hf = static_cast<const ages_pcg_heightfield_desc*>(desc->kind_desc);
        if (!heightfield_ok(*hf) || !tile_hashes(*hf, s)) {
            const ages_result r = heightfield_ok(*hf) ? AGES_ERR_OUT_OF_MEMORY : AGES_ERR_INVALID_ARG;
            w->host.destroy(s);
            return r;
        }
    }

    Strings strings;
    strings.table = &w->strings;
    SourceBuild build = {};
    build.host = &w->host;
    build.space = &w->space;
    build.strings = &strings;
    build.transform = desc->transform;
    build.tags = s->tags;
    build.source_id = desc->source_id;
    Data* data = nullptr;
    const ages_result r = construct(ctx, build, desc->kind, desc->kind_desc, &data);
    if (r < 0 || !data) {
        w->host.destroy(s);
        return r < 0 ? r : AGES_ERR_INTERNAL;
    }
    Hasher crc;
    crc.u64(desc->source_id);
    crc.u64(desc->revision);
    crc.i32(desc->kind);
    data->crc = crc_from(crc.value());
    data->tags = s->tags;
    data_retain(data);
    s->data = data;
    s->bounds = data->vt->bounds ? data->vt->bounds(data) : empty_box();

    dbox dirty = empty_box();
    if (s->kind == AGES_PCG_SOURCE_PARAMS) {
        dirty = everywhere();
    } else if (desc->dirty_hint) {
        dirty = *desc->dirty_hint;
    } else if (old && hf && old->kind == s->kind && old->layout == s->layout && old->tiles.size() == s->tiles.size() &&
               memcmp(&old->transform, &s->transform, sizeof s->transform) == 0 && same_tags(old->tags, s->tags)) {
        dirty = changed_tiles(w, *hf, old, s);
    } else {
        dirty = old ? box_union(old->bounds, s->bounds) : s->bounds;
    }

    const int32_t old_kind = old ? old->kind : 0;
    const TagList old_tags = old ? old->tags : TagList();
    const dbox old_bounds = old ? old->bounds : empty_box();
    const uint32_t at = source_lower_bound(w, s->id);
    if (old) {
        w->sources[at] = s;
        source_free(w, old);
    } else {
        w->sources.insert(at, s);
    }
    if (restore) return AGES_OK;
    dirty_cells(ctx, w, s->kind, s->tags, dirty);
    // Graphs that selected the source before its kind or tags changed.
    if (old_kind && (old_kind != s->kind || !same_tags(old_tags, s->tags)))
        dirty_cells(ctx, w, old_kind, old_tags, box_union(old_bounds, dirty));
    return AGES_OK;
}

ages_result source_remove(ages_plugin_ctx* ctx, ages_pcg_world h, uint64_t id)
{
    World* w = find_world(ctx, h);
    if (!w) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    const uint32_t at = source_lower_bound(w, id);
    if (at >= w->sources.size() || w->sources[at]->id != id) return AGES_ERR_NOT_FOUND;
    Source* s = w->sources[at];
    w->sources.remove_at(at);
    dirty_cells(ctx, w, s->kind, s->tags, s->kind == AGES_PCG_SOURCE_PARAMS ? everywhere() : s->bounds);
    source_free(w, s);
    return AGES_OK;
}

}  // namespace pcg
}  // namespace ages
