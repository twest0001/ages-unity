// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Grass: varieties, exclusion boxes, the per-view set of live cells and the
// instances of a cell. The placement itself is the ported builder.
#include "terrain_vegetation.hpp"

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_terrain_epic.h"

#include <string.h>

namespace ages::terrain {

struct GrassCellRec {
    uint64_t key; // component << 16 | variety << 8 | sub_y << 4 | sub_x
    uint32_t stale;
    uint32_t _pad0;
};

struct GrassViewCells {
    uint64_t view; // 0 = free
    Array<GrassCellRec> live; // sorted by key
};

struct GrassState {
    uint32_t variety_count;
    float density_scale;
    ages_terrain_grass_variety varieties[AGES_TERRAIN_MAX_GRASS_VARIETIES];
    Array<ages_terrain_box> exclusions; // local frame
    GrassViewCells views[AGES_TERRAIN_MAX_VIEWS];
};

namespace {

constexpr uint32_t kChunkGrass = AGES_FOURCC('T', 'R', 'N', 'G');
constexpr float kDropMargin = 1.1f;

bool finite(float v) { return v - v == 0.0f; }

GrassState* ensure_state(ages_plugin_ctx* ctx, Terrain& t)
{
    if (t.grass) return t.grass;
    GrassState* g = ctx->host.create<GrassState>();
    if (!g) return nullptr;
    g->density_scale = 1.0f;
    g->exclusions.init(ctx->host);
    for (GrassViewCells& v : g->views) v.live.init(ctx->host);
    t.grass = g;
    return g;
}

struct Layout {
    uint32_t subsections, per_side;
    float extent_right, extent_forward; // of one cell, host units
};

Layout layout_of(const ages_plugin_ctx& ctx, const Terrain& t, const ages_terrain_grass_variety& v)
{
    const float w = float(t.grid.quads_per_component) * t.grid.layout.spacing_right;
    const float d = float(t.grid.quads_per_component) * t.grid.layout.spacing_forward;
    const float mpu = ctx.space.meters_per_unit;
    Layout l{};
    ages_terrain_epic_grass_layout(w * mpu, d * mpu, v.density, &l.subsections, &l.per_side);
    l.extent_right = w / float(l.subsections);
    l.extent_forward = d / float(l.subsections);
    return l;
}

bool valid_variety(const ages_terrain_grass_variety& v, uint32_t layers)
{
    const float values[] = {v.density, v.placement_jitter, v.start_cull_distance, v.end_cull_distance,
                            v.allowed_weight_min, v.allowed_weight_max, v.max_scale_weight_attenuation,
                            v.scale_right_min, v.scale_right_max, v.scale_forward_min, v.scale_forward_max,
                            v.scale_up_min, v.scale_up_max};
    for (float f : values)
        if (!finite(f)) return false;
    return v.layer < layers && v.scaling >= 0 && v.scaling <= AGES_TERRAIN_SCALING_LOCK_RF && v.density >= 0.0f
        && v.density <= 1.0e6f && v.start_cull_distance >= 0.0f && v.end_cull_distance >= v.start_cull_distance;
}

// Distance from a local position to a cell's box.
float cell_distance(const Terrain& t, const Layout& l, uint32_t component, uint32_t sub_x, uint32_t sub_y, ages_vec3 p)
{
    const uint32_t cx = component % t.grid.layout.components_x, cy = component / t.grid.layout.components_x;
    const float w = float(t.grid.quads_per_component) * t.grid.layout.spacing_right;
    const float d = float(t.grid.quads_per_component) * t.grid.layout.spacing_forward;
    const float x0 = float(cx) * w + float(sub_x) * l.extent_right, y0 = float(cy) * d + float(sub_y) * l.extent_forward;
    const ComponentRange& c = t.component_range[component];
    const auto outside = [](float v, float lo, float hi) { return v < lo ? lo - v : (v > hi ? v - hi : 0.0f); };
    const float dx = outside(p.x, x0, x0 + l.extent_right), dy = outside(p.y, y0, y0 + l.extent_forward);
    const float dz = outside(p.z, c.min_height, c.max_height);
    return dmath::sqrt(dx * dx + dy * dy + dz * dz);
}

struct Candidate {
    float distance;
    uint32_t _pad0;
    uint64_t key;
};

ages_terrain_grass_cell cell_of(uint64_t key)
{
    return ages_terrain_grass_cell{uint32_t(key >> 16), uint32_t(key >> 8) & 255u, uint32_t(key) & 15u,
                                   uint32_t(key >> 4) & 15u};
}

uint32_t mix(uint32_t h, uint32_t v)
{
    h ^= v + 0x9E3779B9u + (h << 6) + (h >> 2);
    h *= 0x85EBCA6Bu;
    return h ^ (h >> 13);
}

void mark_all_stale(GrassState& g)
{
    for (GrassViewCells& v : g.views)
        for (GrassCellRec& c : v.live) c.stale = 1;
}

GrassViewCells* view_cells(GrassState& g, uint64_t view)
{
    for (GrassViewCells& v : g.views)
        if (v.view == view) return &v;
    for (GrassViewCells& v : g.views)
        if (v.view == 0) {
            v.view = view;
            return &v;
        }
    return nullptr;
}

} // namespace

static ages_quat quat_from(const float m[3][3])
{
    const float trace = m[0][0] + m[1][1] + m[2][2];
    if (trace > 0.0f) {
        const float s = dmath::sqrt(trace + 1.0f) * 2.0f;
        return ages_quat{(m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, 0.25f * s};
    }
    if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        const float s = dmath::sqrt(1.0f + m[0][0] - m[1][1] - m[2][2]) * 2.0f;
        return ages_quat{0.25f * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[2][1] - m[1][2]) / s};
    }
    if (m[1][1] > m[2][2]) {
        const float s = dmath::sqrt(1.0f + m[1][1] - m[0][0] - m[2][2]) * 2.0f;
        return ages_quat{(m[0][1] + m[1][0]) / s, 0.25f * s, (m[1][2] + m[2][1]) / s, (m[0][2] - m[2][0]) / s};
    }
    const float s = dmath::sqrt(1.0f + m[2][2] - m[0][0] - m[1][1]) * 2.0f;
    return ages_quat{(m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, 0.25f * s, (m[1][0] - m[0][1]) / s};
}

// A local placement (right, forward, up) to a world transform. The mesh's up is
// space.up, its right and forward are the space's.
ages_transform transform_of(const ages_space& space, ages_vec3 origin, const ages_terrain_epic_placement& p, bool align, float pitch)
{
    float s, c;
    dmath::sincos(p.yaw, &s, &c);
    float sp, cp;
    dmath::sincos(pitch, &sp, &cp);
    // right, forward, up; pitch turns about right
    ages_vec3 axis[3] = {{c, s, 0.0f}, {-s * cp, c * cp, sp}, {s * sp, -c * sp, cp}};
    if (align) {
        const float sign = p.normal[2] < 0.0f ? -1.0f : 1.0f;
        const ages_vec3 n{p.normal[0] * sign, p.normal[1] * sign, p.normal[2] * sign};
        const ages_vec3 x = dmath::normalize(dmath::cross(ages_vec3{0.0f, -1.0f, 0.0f}, n), ages_vec3{1.0f, 0.0f, 0.0f});
        const ages_vec3 y = dmath::cross(n, x);
        for (ages_vec3& a : axis)
            a = dmath::add(dmath::add(dmath::scale(x, a.x), dmath::scale(y, a.y)), dmath::scale(n, a.z));
    }
    const ages_vec3 zero{0.0f, 0.0f, 0.0f};
    const ages_vec3 wr = to_world(space, zero, axis[0].x, axis[0].y, axis[0].z);
    const ages_vec3 wf = to_world(space, zero, axis[1].x, axis[1].y, axis[1].z);
    const ages_vec3 wu = to_world(space, zero, axis[2].x, axis[2].y, axis[2].z);
    const float image[3][3] = {{wr.x, wr.y, wr.z}, {wf.x, wf.y, wf.z}, {wu.x, wu.y, wu.z}};
    const ages_vec3 basis[3] = {space.right, space.forward, space.up};
    float m[3][3] = {};
    for (int k = 0; k < 3; ++k) {
        const float b[3] = {basis[k].x, basis[k].y, basis[k].z};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) m[i][j] += image[k][i] * b[j];
    }
    const auto abs = [](float v) { return v < 0.0f ? -v : v; };
    ages_transform out{};
    out.rot = quat_from(m);
    out.pos = to_world(space, origin, p.position[0], p.position[1], p.position[2]);
    out.scale = ages_vec3{
        p.scale[0] * abs(space.right.x) + p.scale[1] * abs(space.forward.x) + p.scale[2] * abs(space.up.x),
        p.scale[0] * abs(space.right.y) + p.scale[1] * abs(space.forward.y) + p.scale[2] * abs(space.up.y),
        p.scale[0] * abs(space.right.z) + p.scale[1] * abs(space.forward.z) + p.scale[2] * abs(space.up.z)};
    return out;
}

ages_result AGES_CALL b_default_grass_variety(ages_plugin_ctx* ctx, ages_terrain_grass_variety* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const float hundred_metres = 100.0f / ctx->space.meters_per_unit;
    *out = ages_terrain_grass_variety{};
    out->flags = AGES_TERRAIN_GRASS_USE_GRID | AGES_TERRAIN_GRASS_RANDOM_ROTATION | AGES_TERRAIN_GRASS_ALIGN_TO_SURFACE
               | AGES_TERRAIN_GRASS_ALIGN_TO_TRIANGLES;
    out->scaling = AGES_TERRAIN_SCALING_UNIFORM;
    out->density = 400.0f;
    out->placement_jitter = 1.0f;
    out->start_cull_distance = hundred_metres;
    out->end_cull_distance = hundred_metres;
    out->allowed_weight_max = 1.0f;
    out->max_scale_weight_attenuation = 0.5f;
    out->scale_right_min = out->scale_right_max = 1.0f;
    out->scale_forward_min = out->scale_forward_max = 1.0f;
    out->scale_up_min = out->scale_up_max = 1.0f;
    return AGES_OK;
}

ages_result AGES_CALL b_grass_set_varieties(ages_plugin_ctx* ctx, ages_terrain_inst handle,
                                            const ages_terrain_grass_variety* varieties, uint32_t count)
{
    if (!ctx || (!varieties && count) || count > AGES_TERRAIN_MAX_GRASS_VARIETIES) return AGES_ERR_INVALID_ARG;
    Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    for (uint32_t i = 0; i < count; ++i)
        if (!valid_variety(varieties[i], t->grid.layer_count)) return AGES_ERR_INVALID_ARG;
    GrassState* g = ensure_state(ctx, *t);
    if (!g) return AGES_ERR_OUT_OF_MEMORY;
    if (count) memcpy(g->varieties, varieties, count * sizeof(*varieties));
    g->variety_count = count;
    for (GrassViewCells& v : g->views) v.live.clear(); // the host drops everything it holds
    return AGES_OK;
}

ages_result AGES_CALL b_grass_set_exclusions(ages_plugin_ctx* ctx, ages_terrain_inst handle, const ages_terrain_box* boxes,
                                             uint32_t count)
{
    if (!ctx || (!boxes && count) || count > 4096u) return AGES_ERR_INVALID_ARG;
    Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    GrassState* g = ensure_state(ctx, *t);
    if (!g) return AGES_ERR_OUT_OF_MEMORY;
    Array<ages_terrain_box> local(ctx->host, AGES_MEM_STATE);
    if (!local.resize(count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_vec3 a = to_local(ctx->space, t->origin, boxes[i].min), b = to_local(ctx->space, t->origin, boxes[i].max);
        local[i].min = ages_vec3{a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.z < b.z ? a.z : b.z};
        local[i].max = ages_vec3{a.x < b.x ? b.x : a.x, a.y < b.y ? b.y : a.y, a.z < b.z ? b.z : a.z};
    }
    g->exclusions.swap(local);
    mark_all_stale(*g);
    return AGES_OK;
}

ages_result AGES_CALL b_grass_info(ages_plugin_ctx* ctx, ages_terrain_inst handle, uint32_t variety,
                                   ages_terrain_grass_info* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    if (!t->grass || variety >= t->grass->variety_count) return AGES_ERR_NOT_FOUND;
    const ages_terrain_grass_variety& v = t->grass->varieties[variety];
    const Layout l = layout_of(*ctx, *t, v);
    out->sqrt_subsections = l.subsections;
    out->max_per_cell = l.per_side * l.per_side;
    out->start_cull_distance = v.start_cull_distance;
    out->end_cull_distance = v.end_cull_distance;
    return AGES_OK;
}

ages_result AGES_CALL b_grass_update(ages_plugin_ctx* ctx, ages_terrain_inst handle, ages_terrain_view view,
                                     const ages_terrain_grass_view* p, const ages_view* out_build, uint32_t* out_build_count,
                                     const ages_view* out_drop, uint32_t* out_drop_count)
{
    if (!ctx || !p || !out_build || !out_build_count || !out_drop || !out_drop_count || p->size < sizeof(*p))
        return AGES_ERR_INVALID_ARG;
    if (p->version != AGES_TERRAIN_GRASS_VIEW_VERSION) return AGES_ERR_VERSION;
    if (!out_build->data || out_build->stride != sizeof(ages_terrain_grass_cell) || !out_drop->data
        || out_drop->stride != sizeof(ages_terrain_grass_cell))
        return AGES_ERR_INVALID_ARG;
    if (!finite(p->position.x) || !finite(p->position.y) || !finite(p->position.z) || !(p->density_scale >= 0.0f)
        || !(p->cull_distance_scale >= 0.0f) || !finite(p->cull_distance_scale))
        return AGES_ERR_INVALID_ARG;
    Terrain* t = find_terrain(ctx, handle);
    if (!t || !view_belongs(ctx, *t, view.id)) return AGES_ERR_INVALID_HANDLE;
    *out_build_count = 0;
    *out_drop_count = 0;
    GrassState* g = ensure_state(ctx, *t);
    if (!g) return AGES_ERR_OUT_OF_MEMORY;
    const float density = p->density_scale < 1.0f ? p->density_scale : 1.0f;
    if (density != g->density_scale) {
        g->density_scale = density;
        mark_all_stale(*g);
    }
    GrassViewCells* cells = view_cells(*g, view.id);
    if (!cells) return AGES_ERR_INTERNAL;

    const ages_vec3 camera = to_local(ctx->space, t->origin, p->position);
    Array<GrassCellRec> keep(ctx->host, AGES_MEM_STATE);
    Array<uint64_t> drop(ctx->host, AGES_MEM_TEMP);
    Array<Candidate> build(ctx->host, AGES_MEM_TEMP);
    Layout layouts[AGES_TERRAIN_MAX_GRASS_VARIETIES];
    for (uint32_t v = 0; v < g->variety_count; ++v) layouts[v] = layout_of(*ctx, *t, g->varieties[v]);

    const uint32_t components = t->grid.layout.components_x * t->grid.layout.components_y;
    uint32_t at = 0;
    bool ok = true;
    for (uint32_t c = 0; ok && c < components; ++c) {
        for (uint32_t v = 0; ok && v < g->variety_count; ++v) {
            const Layout& l = layouts[v];
            const float end = g->varieties[v].end_cull_distance * p->cull_distance_scale;
            for (uint32_t sy = 0; ok && sy < l.subsections; ++sy) {
                for (uint32_t sx = 0; ok && sx < l.subsections; ++sx) {
                    const uint64_t key = (uint64_t(c) << 16) | (v << 8) | (sy << 4) | sx;
                    while (ok && at < cells->live.size() && cells->live[at].key < key) ok = drop.push(cells->live[at++].key);
                    const bool live = at < cells->live.size() && cells->live[at].key == key;
                    const bool stale = live && cells->live[at].stale;
                    const float distance = cell_distance(*t, l, c, sx, sy, camera);
                    const bool wanted = l.per_side > 0u && density > 0.0f && distance <= end;
                    if (live && !stale && distance <= end * kDropMargin) {
                        ok = ok && keep.push(cells->live[at]);
                    } else {
                        if (live) ok = ok && drop.push(key);
                        if (wanted) ok = ok && build.push(Candidate{distance, 0u, key});
                    }
                    if (live) ++at;
                }
            }
        }
    }
    while (ok && at < cells->live.size()) ok = drop.push(cells->live[at++].key);
    if (!ok) return AGES_ERR_OUT_OF_MEMORY;

    sort(build.data(), build.size(), [](const Candidate& a, const Candidate& b) {
        return a.distance < b.distance || (a.distance == b.distance && a.key < b.key);
    });
    const uint32_t builds = p->build_budget && p->build_budget < build.size() ? p->build_budget : build.size();
    *out_build_count = builds;
    *out_drop_count = drop.size();
    if (out_build->count < builds || out_drop->count < drop.size()) return AGES_ERR_BUFFER_TOO_SMALL;

    for (uint32_t i = 0; i < builds; ++i)
        if (!keep.push(GrassCellRec{build[i].key, 0u, 0u})) return AGES_ERR_OUT_OF_MEMORY;
    sort(keep.data(), keep.size(), [](const GrassCellRec& a, const GrassCellRec& b) { return a.key < b.key; });
    cells->live.swap(keep);
    ages_terrain_grass_cell* b = static_cast<ages_terrain_grass_cell*>(out_build->data);
    for (uint32_t i = 0; i < builds; ++i) b[i] = cell_of(build[i].key);
    ages_terrain_grass_cell* d = static_cast<ages_terrain_grass_cell*>(out_drop->data);
    for (uint32_t i = 0; i < drop.size(); ++i) d[i] = cell_of(drop[i]);
    return AGES_OK;
}

ages_result AGES_CALL b_grass_build_range(ages_plugin_ctx* ctx, ages_terrain_inst handle,
                                          const ages_terrain_grass_cell* cells, uint32_t begin, uint32_t end, uint32_t stride,
                                          ages_transform* out_instances, uint32_t* out_counts)
{
    if (!ctx || !cells || !out_instances || !out_counts || begin > end) return AGES_ERR_INVALID_ARG;
    const Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    const GrassState* g = t->grass;
    if (!g) return begin == end ? AGES_OK : AGES_ERR_NOT_FOUND;
    const Grid& grid = t->grid;
    const uint32_t components = grid.layout.components_x * grid.layout.components_y;

    for (uint32_t i = begin; i < end; ++i) {
        const ages_terrain_grass_cell& cell = cells[i];
        out_counts[i] = 0;
        if (cell.component >= components || cell.variety >= g->variety_count) return AGES_ERR_INVALID_ARG;
        const ages_terrain_grass_variety& v = g->varieties[cell.variety];
        if (v.layer >= grid.layer_count) return AGES_ERR_INVALID_ARG;
        const Layout l = layout_of(*ctx, *t, v);
        if (cell.sub_x >= l.subsections || cell.sub_y >= l.subsections) return AGES_ERR_INVALID_ARG;
        if (stride < l.per_side * l.per_side) return AGES_ERR_INVALID_ARG;
        // A density scale below 1 thins the candidates.
        const float scaled = float(l.per_side) * dmath::sqrt(g->density_scale);
        uint32_t side = uint32_t(scaled);
        if (float(side) < scaled) ++side;
        if (side == 0u) continue;

        // Halton indices run on over the halton varieties of a component.
        uint32_t halton = 0;
        if (!(v.flags & AGES_TERRAIN_GRASS_USE_GRID)) {
            halton = 1u;
            for (uint32_t u = 0; u < cell.variety; ++u) {
                if (g->varieties[u].flags & AGES_TERRAIN_GRASS_USE_GRID) continue;
                const Layout other = layout_of(*ctx, *t, g->varieties[u]);
                halton += other.per_side * other.per_side * other.subsections * other.subsections;
            }
            halton += (cell.sub_x * l.subsections + cell.sub_y) * l.per_side * l.per_side;
        }

        const uint32_t capacity = side * side < stride ? side * side : stride;
        float* scratch = halton ? nullptr
            : ctx->host.alloc<float>(uint64_t(side) * side * AGES_TERRAIN_EPIC_GRASS_SCRATCH, AGES_MEM_TEMP);
        ages_terrain_epic_placement* placed = ctx->host.alloc<ages_terrain_epic_placement>(capacity, AGES_MEM_TEMP);
        if (!placed || (!halton && !scratch)) {
            ctx->host.free(scratch);
            ctx->host.free(placed);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        ages_terrain_epic_grass_input in{};
        in.variety = &v;
        in.heights = grid.heights;
        in.weights = grid.weights + size_t(v.layer) * grid.grid_x * grid.grid_y;
        in.visibility = grid.visibility;
        in.grid_x = grid.grid_x;
        in.grid_y = grid.grid_y;
        in.spacing_right = grid.layout.spacing_right;
        in.spacing_forward = grid.layout.spacing_forward;
        in.height_step = grid.layout.height_step;
        const float q = float(grid.quads_per_component);
        in.cell_min_right = float(cell.component % grid.layout.components_x) * q * in.spacing_right
                          + float(cell.sub_x) * l.extent_right;
        in.cell_min_forward = float(cell.component / grid.layout.components_x) * q * in.spacing_forward
                            + float(cell.sub_y) * l.extent_forward;
        in.cell_extent_right = l.extent_right;
        in.cell_extent_forward = l.extent_forward;
        in.sqrt_max = side;
        in.halton_base = halton;
        uint32_t seed = mix(mix(mix(v.seed, cell.component), cell.variety), cell.sub_x | (cell.sub_y << 8));
        in.seed = int32_t(seed ? seed : 1u);
        in.exclusions = g->exclusions.data();
        in.exclusion_count = g->exclusions.size();
        in.scratch = scratch;

        const uint32_t count = ages_terrain_epic_grass_build(&in, placed, capacity);
        const bool align = (v.flags & AGES_TERRAIN_GRASS_ALIGN_TO_SURFACE) != 0u;
        ages_transform* out = out_instances + size_t(i) * stride;
        for (uint32_t k = 0; k < count; ++k) out[k] = transform_of(ctx->space, t->origin, placed[k], align, 0.0f);
        out_counts[i] = count;
        ctx->host.free(scratch);
        ctx->host.free(placed);
    }
    return AGES_OK;
}

ages_result grass_on_edit(ages_plugin_ctx*, Terrain& t, const ages_terrain_dirty& d)
{
    if (!t.grass) return AGES_OK;
    for (GrassViewCells& v : t.grass->views)
        for (GrassCellRec& c : v.live) {
            const uint32_t component = uint32_t(c.key >> 16);
            const uint32_t x = component % t.grid.layout.components_x, y = component / t.grid.layout.components_x;
            if (x >= d.component_x0 && x < d.component_x1 && y >= d.component_y0 && y < d.component_y1) c.stale = 1;
        }
    return AGES_OK;
}

void grass_on_view_destroy(ages_plugin_ctx*, Terrain& t, uint64_t view_id)
{
    if (!t.grass) return;
    for (GrassViewCells& v : t.grass->views)
        if (v.view == view_id) {
            v.view = 0;
            v.live.reset();
        }
}

void grass_free(ages_plugin_ctx* ctx, Terrain& t)
{
    ctx->host.destroy(t.grass);
    t.grass = nullptr;
}

// One chunk per terrain with grass, live cells included, so that the lists a
// host sees do not change across a swap.
bool grass_save(ages_plugin_ctx* ctx, BlobWriter& w)
{
    for (uint32_t i = 0; i < ctx->terrain_ids.size(); ++i) {
        const GrassState* g = ctx->terrains[ctx->terrain_ids.index_at(i)]->grass;
        if (!g) continue;
        w.begin_chunk(kChunkGrass, 1, AGES_CHUNK_REQUIRED);
        w.put(i);
        w.put(g->variety_count);
        w.put(g->density_scale);
        const uint32_t boxes = g->exclusions.size();
        w.put(boxes);
        w.write(g->varieties, g->variety_count * sizeof(g->varieties[0]));
        w.write(g->exclusions.data(), uint64_t(boxes) * sizeof(ages_terrain_box));
        for (const GrassViewCells& v : g->views) {
            const uint32_t live = v.live.size();
            w.put(v.view);
            w.put(live);
            w.write(v.live.data(), uint64_t(live) * sizeof(GrassCellRec));
        }
        w.end_chunk();
    }
    return w.ok();
}

ages_result grass_load(ages_plugin_ctx* ctx, BlobReader& r)
{
    uint32_t dense = 0, count = 0, boxes = 0;
    float density = 1.0f;
    ages_result res = r.get(&dense);
    if (res == AGES_OK) res = r.get(&count);
    if (res == AGES_OK) res = r.get(&density);
    if (res == AGES_OK) res = r.get(&boxes);
    if (res != AGES_OK) return res;
    if (dense >= ctx->terrain_ids.size() || count > AGES_TERRAIN_MAX_GRASS_VARIETIES || !(density >= 0.0f && density <= 1.0f))
        return AGES_ERR_CORRUPT_DATA;
    Terrain& t = *ctx->terrains[ctx->terrain_ids.index_at(dense)];
    GrassState* g = ensure_state(ctx, t);
    if (!g) return AGES_ERR_OUT_OF_MEMORY;
    g->variety_count = count;
    g->density_scale = density;
    res = r.read(g->varieties, uint64_t(count) * sizeof(g->varieties[0]));
    if (res != AGES_OK) return res;
    for (uint32_t i = 0; i < count; ++i)
        if (!valid_variety(g->varieties[i], t.grid.layer_count)) return AGES_ERR_CORRUPT_DATA;
    res = r.read_array(&g->exclusions, boxes);
    if (res != AGES_OK) return res;
    for (GrassViewCells& v : g->views) {
        uint32_t live = 0;
        res = r.get(&v.view);
        if (res == AGES_OK) res = r.get(&live);
        if (res == AGES_OK) res = r.read_array(&v.live, live);
        if (res != AGES_OK) return res;
    }
    return AGES_OK;
}

} // namespace ages::terrain
