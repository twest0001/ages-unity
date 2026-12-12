// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Foliage: defaults, tile simulation across the host's threads, placement over a
// region of a terrain, instance sets with a culling grid, and their state.
// The simulation and tile composition are the ported code.
#include "terrain_vegetation.hpp"

#include "ages/core/dmath.hpp"

#include <string.h>

namespace ages::terrain {

struct FoliageItem {
    ages_terrain_foliage_instance instance;
    uint64_t cell;
};

struct FoliageCell {
    uint64_t key;
    uint32_t first, count;
    ages_vec3 center; // world
    float radius;
};

namespace {

constexpr uint32_t kChunkFoliage = AGES_FOURCC('T', 'R', 'N', 'F');
constexpr uint32_t kMaxSets = AGES_TERRAIN_MAX_TERRAINS * AGES_TERRAIN_MAX_FOLIAGE_SETS;
constexpr uint32_t kMaxTiles = 64u;
constexpr uint32_t kMaxRegionTiles = 65536u;
constexpr float kHalfPi = 1.57079632679489661923f;

bool finite(float v) { return v - v == 0.0f; }
float larger(float a, float b) { return a > b ? a : b; }

bool valid_types(const ages_terrain_foliage_type_desc* types, uint32_t count)
{
    if (!types || count == 0u || count > AGES_TERRAIN_MAX_FOLIAGE_TYPES) return false;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_terrain_foliage_type_desc& t = types[i];
        const float values[] = {t.min_layer_weight, t.min_exclusion_layer_weight, t.align_max_angle, t.random_pitch_angle,
                                t.slope_min, t.slope_max, t.height_min, t.height_max, t.offset_up_min, t.offset_up_max,
                                t.scale_right_min, t.scale_right_max, t.scale_forward_min, t.scale_forward_max,
                                t.scale_up_min, t.scale_up_max, t.collision_radius, t.shade_radius, t.initial_seed_density,
                                t.average_spread_distance, t.spread_variance, t.max_initial_seed_offset,
                                t.max_initial_age, t.max_age, t.overlap_priority, t.procedural_scale_min,
                                t.procedural_scale_max, t.cull_start_distance, t.cull_end_distance};
        for (float f : values)
            if (!finite(f)) return false;
        for (uint32_t k = 0; k < AGES_TERRAIN_CURVE_SAMPLES; ++k)
            if (!finite(t.scale_curve[k]) || !finite(t.falloff_curve[k])) return false;
        if (t.scaling < 0 || t.scaling > AGES_TERRAIN_SCALING_LOCK_RF) return false;
        if (t.collision_radius < 0.0f || t.shade_radius < 0.0f || t.max_age < 0.0f || t.max_age > 10000.0f
            || t.max_initial_age < 0.0f)
            return false;
        if (t.procedural_scale_min < 0.0f || t.procedural_scale_max < 0.0f) return false;
        if (t.initial_seed_density < 0.0f || t.initial_seed_density > 1.0e4f) return false;
        if (t.num_steps < 0 || t.num_steps > 256 || t.seeds_per_step < 0 || t.seeds_per_step > 64) return false;
    }
    return true;
}

bool valid_sim(const ages_terrain_foliage_sim_desc* sim)
{
    return sim && sim->size == sizeof(*sim) && sim->version == AGES_TERRAIN_FOLIAGE_SIM_VERSION && finite(sim->tile_size)
        && sim->tile_size > 0.0f && finite(sim->tile_overlap) && sim->tile_overlap >= 0.0f
        && sim->tile_overlap <= sim->tile_size && sim->unique_tiles >= 1u && sim->unique_tiles <= kMaxTiles;
}

// ---- simulate -------------------------------------------------------------------

struct SimJob {
    const ages_host_api* api;
    const ages_terrain_foliage_type_desc* types;
    uint32_t type_count;
    const ages_terrain_foliage_sim_desc* sim;
    float unit; // one centimetre in host units
    int32_t seed[kMaxTiles];
    ages_terrain_foliage_seed* out[kMaxTiles];
    uint32_t count[kMaxTiles];
    ages_result result[kMaxTiles];
};

void AGES_CALL simulate_range(void* user, uint32_t begin, uint32_t end, uint32_t)
{
    SimJob& job = *static_cast<SimJob*>(user);
    for (uint32_t i = begin; i < end; ++i)
        job.result[i] = ages_terrain_epic_foliage_tile(job.api, job.types, job.type_count, job.sim, job.unit, i,
                                                       job.seed[i], &job.out[i], &job.count[i]);
}

} // namespace

// ---- sets ------------------------------------------------------------------------

struct FoliageSet {
    uint64_t terrain;
    float cell_size;
    uint32_t type_count;
    uint32_t next_id;
    uint32_t content_version;
    uint32_t max_per_cell;
    Array<ages_terrain_foliage_type_desc> types;
    Array<FoliageItem> items; // sorted by (cell, id)
    Array<FoliageCell> cells;
};

struct FoliageState {
    HandlePool pool;
    Array<FoliageSet*> sets; // by handle index
};

namespace {

FoliageState* ensure_state(ages_plugin_ctx* ctx)
{
    if (ctx->foliage) return ctx->foliage;
    FoliageState* f = ctx->host.create<FoliageState>();
    if (!f) return nullptr;
    f->pool.init(ctx->host, kMaxSets);
    f->sets.init(ctx->host);
    ctx->foliage = f;
    return f;
}

FoliageSet* find_set(ages_plugin_ctx* ctx, ages_terrain_foliage_set handle)
{
    FoliageState* f = ctx->foliage;
    if (!f || !f->pool.valid(handle.id)) return nullptr;
    return f->sets[HandlePool::index(handle.id)];
}

FoliageSet* new_set(ages_plugin_ctx* ctx)
{
    FoliageSet* s = ctx->host.create<FoliageSet>();
    if (!s) return nullptr;
    s->next_id = 1;
    s->types.init(ctx->host);
    s->items.init(ctx->host);
    s->cells.init(ctx->host);
    return s;
}

void destroy_set(ages_plugin_ctx* ctx, uint64_t id)
{
    FoliageState& f = *ctx->foliage;
    const uint32_t index = HandlePool::index(id);
    ctx->host.destroy(f.sets[index]);
    f.sets[index] = nullptr;
    f.pool.free(id);
}

uint32_t cell_coord(float v, float size)
{
    float q = v / size;
    q = q > -1.0e9f ? (q < 1.0e9f ? q : 1.0e9f) : -1.0e9f;
    int32_t i = int32_t(q);
    if (float(i) > q) --i;
    return uint32_t(i) + 0x80000000u;
}

uint64_t cell_key(const ages_space& space, float size, ages_vec3 position)
{
    const ages_vec3 p = to_local(space, ages_vec3{0.0f, 0.0f, 0.0f}, position);
    return (uint64_t(cell_coord(p.y, size)) << 32) | cell_coord(p.x, size);
}

float instance_radius(const FoliageSet& s, const ages_terrain_foliage_instance& i)
{
    const ages_terrain_foliage_type_desc& t = s.types[i.type];
    const ages_vec3 k = i.transform.scale;
    return larger(t.collision_radius, t.shade_radius) * larger(k.x, larger(k.y, k.z));
}

// Sort the items and rebuild the cells. cells must have room for one per item.
void rebuild(FoliageSet& s)
{
    sort(s.items.data(), s.items.size(), [](const FoliageItem& a, const FoliageItem& b) {
        return a.cell != b.cell ? a.cell < b.cell : a.instance.id < b.instance.id;
    });
    s.cells.clear();
    s.max_per_cell = 0;
    for (uint32_t i = 0; i < s.items.size();) {
        uint32_t end = i;
        ages_vec3 lo = s.items[i].instance.transform.pos, hi = lo;
        while (end < s.items.size() && s.items[end].cell == s.items[i].cell) {
            const ages_vec3 p = s.items[end++].instance.transform.pos;
            lo = ages_vec3{p.x < lo.x ? p.x : lo.x, p.y < lo.y ? p.y : lo.y, p.z < lo.z ? p.z : lo.z};
            hi = ages_vec3{larger(p.x, hi.x), larger(p.y, hi.y), larger(p.z, hi.z)};
        }
        FoliageCell c{};
        c.key = s.items[i].cell;
        c.first = i;
        c.count = end - i;
        c.center = dmath::scale(dmath::add(lo, hi), 0.5f);
        for (uint32_t k = i; k < end; ++k) {
            const ages_vec3 d = dmath::sub(s.items[k].instance.transform.pos, c.center);
            c.radius = larger(c.radius, dmath::sqrt(dmath::dot(d, d)) + instance_radius(s, s.items[k].instance));
        }
        s.cells.push(c); // reserved by the caller
        s.max_per_cell = c.count > s.max_per_cell ? c.count : s.max_per_cell;
        i = end;
    }
}

void remove_marked(FoliageSet& s, uint32_t* out_removed)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < s.items.size(); ++i)
        if (s.items[i].instance.id != 0u) s.items[n++] = s.items[i];
    const uint32_t removed = s.items.size() - n;
    if (out_removed) *out_removed = removed;
    if (!removed) return;
    s.items.resize(n);
    rebuild(s);
    ++s.content_version;
}

// ---- placement -------------------------------------------------------------------

uint32_t hash_position(float x, float y, uint32_t salt)
{
    union { float f; uint32_t u; } a = {x}, b = {y};
    uint32_t h = a.u * 0x9E3779B1u ^ (b.u + 0x7F4A7C15u + salt);
    h ^= h >> 16;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    h *= 0xC2B2AE35u;
    return h ^ (h >> 16);
}

float curve_at(const float* curve, float t)
{
    const float at = t * float(AGES_TERRAIN_CURVE_SAMPLES - 1u);
    uint32_t i = uint32_t(at);
    if (i > AGES_TERRAIN_CURVE_SAMPLES - 2u) i = AGES_TERRAIN_CURVE_SAMPLES - 2u;
    return curve[i] + (curve[i + 1u] - curve[i]) * (at - float(i));
}

float random_between(ages_terrain_epic_random* r, float lo, float hi)
{
    return lo + (hi - lo) * ages_terrain_epic_random_fraction(r);
}

// Filters one composed seed against the terrain; true when it becomes an instance.
bool place_one(const ages_plugin_ctx& ctx, const Terrain& t, const ages_terrain_foliage_type_desc& type,
               const ages_terrain_foliage_region& region, const ages_terrain_foliage_seed& seed, float right,
               float forward, ages_terrain_foliage_instance* out)
{
    if (!(right >= region.min_right && right < region.max_right && forward >= region.min_forward
          && forward < region.max_forward))
        return false;
    float height = 0.0f;
    ages_vec3 normal{0.0f, 0.0f, 1.0f};
    if (!surface_at(t.grid, right, forward, &height, &normal) || hole_at(t.grid, right, forward)) return false;
    const float up = normal.z < -1.0f ? -1.0f : (normal.z > 1.0f ? 1.0f : normal.z);
    const float horizontal = dmath::sqrt(larger(0.0f, 1.0f - up * up));
    const float slope = dmath::atan2(horizontal, up);
    if (!ages_terrain_epic_foliage_passes(&type, slope, height, weight_at(t.grid, type.layer, right, forward),
                                          weight_at(t.grid, type.exclusion_layer, right, forward)))
        return false;

    ages_terrain_epic_random random;
    ages_terrain_epic_random_init(&random, int32_t(hash_position(right, forward, seed.type)));
    const float half_x = 0.5f * (region.max_right - region.min_right);
    const float half_y = 0.5f * (region.max_forward - region.min_forward);
    const float dx = (right - region.min_right - half_x) / half_x, dy = (forward - region.min_forward - half_y) / half_y;
    const float from_centre = dmath::sqrt(dx * dx + dy * dy);
    const float keep = curve_at(type.falloff_curve, from_centre < 1.0f ? from_centre : 1.0f);
    if (keep < 1.0f && ages_terrain_epic_random_fraction(&random) >= keep) return false;

    ages_terrain_epic_placement p{};
    p.position[0] = right;
    p.position[1] = forward;
    p.position[2] = height + random_between(&random, type.offset_up_min, type.offset_up_max);
    p.yaw = seed.yaw;
    const float a = random_between(&random, type.scale_right_min, type.scale_right_max);
    const float b = random_between(&random, type.scale_forward_min, type.scale_forward_max);
    const float c = random_between(&random, type.scale_up_min, type.scale_up_max);
    p.scale[0] = seed.scale * a;
    p.scale[1] = seed.scale * (type.scaling == AGES_TERRAIN_SCALING_FREE ? b : a);
    p.scale[2] = seed.scale * (type.scaling == AGES_TERRAIN_SCALING_UNIFORM ? a : c);
    // Tilt toward the ground normal by at most align_max_angle.
    if (type.align_max_angle > 0.0f && slope > type.align_max_angle && horizontal > 0.0f) {
        float s, k;
        dmath::sincos(type.align_max_angle < kHalfPi ? type.align_max_angle : kHalfPi, &s, &k);
        normal = ages_vec3{normal.x / horizontal * s, normal.y / horizontal * s, k};
    }
    p.normal[0] = normal.x;
    p.normal[1] = normal.y;
    p.normal[2] = normal.z;
    out->transform = transform_of(ctx.space, t.origin, p, (type.flags & AGES_TERRAIN_FOLIAGE_ALIGN_TO_NORMAL) != 0,
                                  seed.pitch);
    out->type = seed.type;
    out->id = 0;
    return true;
}

int32_t floor_to_int(float v)
{
    v = v > -1.0e9f ? (v < 1.0e9f ? v : 1.0e9f) : -1.0e9f;
    const int32_t i = int32_t(v);
    return float(i) > v ? i - 1 : i;
}

} // namespace

// ---- table ---------------------------------------------------------------------------

ages_result AGES_CALL b_default_foliage_type(ages_plugin_ctx* ctx, ages_terrain_foliage_type_desc* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const float cm = 0.01f / ctx->space.meters_per_unit; // UE's defaults are in centimetres
    *out = ages_terrain_foliage_type_desc{};
    out->flags = AGES_TERRAIN_FOLIAGE_RANDOM_YAW | AGES_TERRAIN_FOLIAGE_ALIGN_TO_NORMAL;
    out->scaling = AGES_TERRAIN_SCALING_UNIFORM;
    out->layer = out->exclusion_layer = AGES_TERRAIN_NO_LAYER;
    out->min_layer_weight = out->min_exclusion_layer_weight = 0.5f;
    out->slope_max = 0.78539816339744830962f; // 45 degrees
    out->height_min = -262144.0f * cm;
    out->height_max = 262144.0f * cm;
    out->scale_right_min = out->scale_right_max = 1.0f;
    out->scale_forward_min = out->scale_forward_max = 1.0f;
    out->scale_up_min = out->scale_up_max = 1.0f;
    out->collision_radius = out->shade_radius = 100.0f * cm;
    out->initial_seed_density = 1.0f;
    out->average_spread_distance = 50.0f * cm;
    out->spread_variance = 150.0f * cm;
    out->seeds_per_step = 3;
    out->num_steps = 3;
    out->max_age = 10.0f;
    out->procedural_scale_min = 1.0f;
    out->procedural_scale_max = 3.0f;
    for (uint32_t i = 0; i < AGES_TERRAIN_CURVE_SAMPLES; ++i) {
        out->scale_curve[i] = float(i) / float(AGES_TERRAIN_CURVE_SAMPLES - 1u);
        out->falloff_curve[i] = 1.0f;
    }
    return AGES_OK;
}

ages_result AGES_CALL b_default_foliage_sim(ages_plugin_ctx* ctx, ages_terrain_foliage_sim_desc* out)
{
    if (!ctx || !out || out->size != sizeof(*out) || out->version != AGES_TERRAIN_FOLIAGE_SIM_VERSION)
        return AGES_ERR_INVALID_ARG;
    *out = ages_terrain_foliage_sim_desc{};
    out->size = sizeof(*out);
    out->version = AGES_TERRAIN_FOLIAGE_SIM_VERSION;
    out->tile_size = 100.0f / ctx->space.meters_per_unit;
    out->unique_tiles = 10;
    out->random_seed = 42;
    return AGES_OK;
}

ages_result AGES_CALL b_foliage_simulate(ages_plugin_ctx* ctx, const ages_terrain_foliage_type_desc* types,
                                         uint32_t type_count, const ages_terrain_foliage_sim_desc* sim,
                                         const ages_view* out_seeds, uint32_t* out_count)
{
    if (!ctx || !out_seeds || !out_count || !valid_types(types, type_count) || !valid_sim(sim)
        || (out_seeds->data && out_seeds->stride != sizeof(ages_terrain_foliage_seed)))
        return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    SimJob* job = ctx->host.create<SimJob>();
    if (!job) return AGES_ERR_OUT_OF_MEMORY;
    const ages_host_api* api = ctx->host.api();
    job->api = api;
    job->types = types;
    job->type_count = type_count;
    job->sim = sim;
    job->unit = 0.01f / ctx->space.meters_per_unit;
    ages_terrain_epic_foliage_tile_seeds(sim->random_seed, sim->unique_tiles, job->seed);
    api->parallel_for(api->user, sim->unique_tiles, 1, simulate_range, job);

    ages_result res = AGES_OK;
    uint64_t total = 0;
    for (uint32_t i = 0; i < sim->unique_tiles; ++i) {
        if (job->result[i] != AGES_OK && res == AGES_OK) res = job->result[i];
        total += job->count[i];
    }
    if (res == AGES_OK) {
        *out_count = uint32_t(total);
        if (total && (!out_seeds->data || out_seeds->count < total)) res = AGES_ERR_BUFFER_TOO_SMALL;
    }
    if (res == AGES_OK) {
        auto* out = static_cast<ages_terrain_foliage_seed*>(out_seeds->data);
        for (uint32_t i = 0; i < sim->unique_tiles; ++i) {
            if (job->count[i]) memcpy(out, job->out[i], job->count[i] * sizeof(*out));
            out += job->count[i];
        }
    }
    for (uint32_t i = 0; i < sim->unique_tiles; ++i)
        if (job->out[i]) ctx->host.free(job->out[i]);
    ctx->host.destroy(job);
    return res;
}

ages_result AGES_CALL b_foliage_place(ages_plugin_ctx* ctx, ages_terrain_inst handle,
                                      const ages_terrain_foliage_type_desc* types, uint32_t type_count,
                                      const ages_cview* seeds, const ages_terrain_foliage_sim_desc* sim,
                                      const ages_terrain_foliage_region* region, const ages_view* out_instances,
                                      uint32_t* out_count)
{
    if (!ctx || !seeds || !out_instances || !out_count || !valid_types(types, type_count) || !valid_sim(sim) || !region
        || region->size != sizeof(*region) || region->version != AGES_TERRAIN_FOLIAGE_REGION_VERSION
        || (seeds->count && (!seeds->data || seeds->stride != sizeof(ages_terrain_foliage_seed)))
        || seeds->count > AGES_TERRAIN_MAX_FOLIAGE_INSTANCES
        || (out_instances->data && out_instances->stride != sizeof(ages_terrain_foliage_instance))
        || !(region->min_right < region->max_right && region->min_forward < region->max_forward)
        || !finite(region->min_right) || !finite(region->max_right) || !finite(region->min_forward)
        || !finite(region->max_forward))
        return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    const Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;

    // Seeds arrive grouped by tile.
    const auto* all = static_cast<const ages_terrain_foliage_seed*>(seeds->data);
    uint32_t first[kMaxTiles] = {}, count[kMaxTiles] = {};
    for (uint32_t i = 0, previous = 0; i < uint32_t(seeds->count); ++i) {
        const ages_terrain_foliage_seed& s = all[i];
        if (s.tile >= sim->unique_tiles || s.tile < previous || s.type >= type_count || !finite(s.right)
            || !finite(s.forward) || !finite(s.scale) || !finite(s.age) || !finite(s.yaw) || !finite(s.pitch))
            return AGES_ERR_INVALID_ARG;
        if (count[s.tile]++ == 0) first[s.tile] = i;
        previous = s.tile;
    }

    const float size = sim->tile_size;
    const int32_t x0 = floor_to_int(region->min_right / size), y0 = floor_to_int(region->min_forward / size);
    const int64_t nx = int64_t(floor_to_int(region->max_right / size)) - x0 + 1;
    const int64_t ny = int64_t(floor_to_int(region->max_forward / size)) - y0 + 1;
    if (nx > kMaxRegionTiles || ny > kMaxRegionTiles || nx * ny > int64_t(kMaxRegionTiles)) return AGES_ERR_INVALID_ARG;

    Array<ages_terrain_foliage_seed> composed(ctx->host, AGES_MEM_TEMP);
    Array<ages_terrain_foliage_instance> placed(ctx->host, AGES_MEM_TEMP);
    for (int32_t y = 0; y < int32_t(ny); ++y) {
        for (int32_t x = 0; x < int32_t(nx); ++x) {
            const ages_terrain_foliage_seed* parts[4] = {};
            uint32_t counts[4] = {};
            uint32_t capacity = 0;
            for (int p = 0; p < 4; ++p) {
                const int32_t px = x + (p & 1), py = y + (p >> 1);
                if (px >= int32_t(nx) || py >= int32_t(ny)) continue;
                const uint32_t tile = ages_terrain_epic_foliage_tile_at(x0 + px, y0 + py, sim->unique_tiles);
                if (!count[tile]) continue;
                parts[p] = all + first[tile];
                counts[p] = count[tile];
                capacity += count[tile];
            }
            if (!capacity) continue;
            if (!composed.resize(capacity)) return AGES_ERR_OUT_OF_MEMORY;
            uint32_t n = 0;
            const ages_result res = ages_terrain_epic_foliage_compose(ctx->host.api(), types, type_count, sim, parts, counts,
                                                                      x == 0, y == 0, composed.data(), capacity, &n);
            if (res != AGES_OK) return res;
            const float origin_right = float(x0 + x) * size, origin_forward = float(y0 + y) * size;
            for (uint32_t i = 0; i < n; ++i) {
                const ages_terrain_foliage_seed& s = composed[i];
                ages_terrain_foliage_instance instance{};
                if (!place_one(*ctx, *t, types[s.type], *region, s, origin_right + s.right, origin_forward + s.forward,
                               &instance))
                    continue;
                if (placed.size() >= AGES_TERRAIN_MAX_FOLIAGE_INSTANCES || !placed.push(instance))
                    return AGES_ERR_OUT_OF_MEMORY;
            }
        }
    }
    *out_count = placed.size();
    if (!placed.empty()) {
        if (!out_instances->data || out_instances->count < placed.size()) return AGES_ERR_BUFFER_TOO_SMALL;
        memcpy(out_instances->data, placed.data(), size_t(placed.size()) * sizeof(ages_terrain_foliage_instance));
    }
    return AGES_OK;
}

ages_result AGES_CALL b_foliage_set_create(ages_plugin_ctx* ctx, ages_terrain_inst handle,
                                           const ages_terrain_foliage_type_desc* types, uint32_t type_count, float cell_size,
                                           ages_terrain_foliage_set* out)
{
    if (!ctx || !out || !valid_types(types, type_count) || !finite(cell_size) || !(cell_size > 0.0f))
        return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (!find_terrain(ctx, handle)) return AGES_ERR_INVALID_HANDLE;
    FoliageState* f = ensure_state(ctx);
    if (!f) return AGES_ERR_OUT_OF_MEMORY;
    uint32_t on_terrain = 0;
    for (uint32_t i = 0; i < f->pool.size(); ++i)
        on_terrain += f->sets[f->pool.index_at(i)]->terrain == handle.id;
    if (on_terrain >= AGES_TERRAIN_MAX_FOLIAGE_SETS) return AGES_ERR_OUT_OF_MEMORY;
    FoliageSet* s = new_set(ctx);
    if (!s || !s->types.append(types, type_count)) {
        ctx->host.destroy(s);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    s->terrain = handle.id;
    s->cell_size = cell_size;
    s->type_count = type_count;
    const uint64_t id = f->pool.alloc();
    const uint32_t index = id == AGES_NULL_ID ? 0u : HandlePool::index(id);
    if (id == AGES_NULL_ID || (index >= f->sets.size() && !f->sets.resize(index + 1u))) {
        if (id != AGES_NULL_ID) f->pool.free(id);
        ctx->host.destroy(s);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    f->sets[index] = s;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL b_foliage_set_destroy(ages_plugin_ctx* ctx, ages_terrain_foliage_set handle)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (!find_set(ctx, handle)) return AGES_ERR_INVALID_HANDLE;
    destroy_set(ctx, handle.id);
    return AGES_OK;
}

ages_result AGES_CALL b_foliage_add(ages_plugin_ctx* ctx, ages_terrain_foliage_set handle, const ages_cview* instances,
                                    const ages_view* out_ids)
{
    if (!ctx || !instances || (instances->count && (!instances->data
        || instances->stride != sizeof(ages_terrain_foliage_instance))))
        return AGES_ERR_INVALID_ARG;
    FoliageSet* s = find_set(ctx, handle);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    if (instances->count > AGES_TERRAIN_MAX_FOLIAGE_INSTANCES - s->items.size()) return AGES_ERR_INVALID_ARG;
    const uint32_t n = uint32_t(instances->count);
    if (!n) return AGES_OK;
    uint32_t* ids = nullptr;
    if (out_ids && out_ids->data) {
        if (out_ids->stride != sizeof(uint32_t)) return AGES_ERR_INVALID_ARG;
        if (out_ids->count < n) return AGES_ERR_BUFFER_TOO_SMALL;
        ids = static_cast<uint32_t*>(out_ids->data);
    }
    const auto* in = static_cast<const ages_terrain_foliage_instance*>(instances->data);
    for (uint32_t i = 0; i < n; ++i) {
        const ages_transform& x = in[i].transform;
        if (in[i].type >= s->type_count || !finite(x.pos.x) || !finite(x.pos.y) || !finite(x.pos.z) || !finite(x.scale.x)
            || !finite(x.scale.y) || !finite(x.scale.z))
            return AGES_ERR_INVALID_ARG;
    }
    if (0xFFFFFFFFu - s->next_id < n) return AGES_ERR_INVALID_ARG;
    if (!s->items.reserve(s->items.size() + n) || !s->cells.reserve(s->items.size() + n)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < n; ++i) {
        FoliageItem item{};
        item.instance = in[i];
        item.instance.id = s->next_id++;
        item.cell = cell_key(ctx->space, s->cell_size, item.instance.transform.pos);
        s->items.push(item);
        if (ids) ids[i] = item.instance.id;
    }
    rebuild(*s);
    ++s->content_version;
    return AGES_OK;
}

ages_result AGES_CALL b_foliage_remove(ages_plugin_ctx* ctx, ages_terrain_foliage_set handle, const uint32_t* ids,
                                       uint32_t count)
{
    if (!ctx || (!ids && count)) return AGES_ERR_INVALID_ARG;
    FoliageSet* s = find_set(ctx, handle);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    Array<uint32_t> sorted(ctx->host, AGES_MEM_TEMP);
    if (!sorted.append(ids, count)) return AGES_ERR_OUT_OF_MEMORY;
    sort(sorted.data(), sorted.size(), [](uint32_t a, uint32_t b) { return a < b; });
    for (FoliageItem& item : s->items) {
        uint32_t lo = 0, hi = sorted.size();
        while (lo < hi) {
            const uint32_t mid = (lo + hi) / 2u;
            if (sorted[mid] < item.instance.id) lo = mid + 1u;
            else hi = mid;
        }
        if (lo < sorted.size() && sorted[lo] == item.instance.id) item.instance.id = 0;
    }
    remove_marked(*s, nullptr);
    return AGES_OK;
}

ages_result AGES_CALL b_foliage_remove_radius(ages_plugin_ctx* ctx, ages_terrain_foliage_set handle, const ages_vec3* center,
                                              float radius, uint64_t type_mask, uint32_t* out_removed)
{
    if (!ctx || !center || !(radius >= 0.0f)) return AGES_ERR_INVALID_ARG;
    if (out_removed) *out_removed = 0;
    FoliageSet* s = find_set(ctx, handle);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    const float limit = radius * radius;
    for (FoliageItem& item : s->items) {
        if (!((type_mask >> item.instance.type) & 1u)) continue;
        const ages_vec3 d = to_local(ctx->space, *center, item.instance.transform.pos);
        if (d.x * d.x + d.y * d.y <= limit) item.instance.id = 0;
    }
    remove_marked(*s, out_removed);
    return AGES_OK;
}

ages_result AGES_CALL b_foliage_set_info(ages_plugin_ctx* ctx, ages_terrain_foliage_set handle, ages_terrain_foliage_info* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const FoliageSet* s = find_set(ctx, handle);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    *out = ages_terrain_foliage_info{s->items.size(), s->cells.size(), s->max_per_cell, s->content_version};
    return AGES_OK;
}

ages_result AGES_CALL b_foliage_get(ages_plugin_ctx* ctx, ages_terrain_foliage_set handle, const ages_view* out_instances,
                                    uint32_t* out_count)
{
    if (!ctx || !out_instances || !out_count
        || (out_instances->data && out_instances->stride != sizeof(ages_terrain_foliage_instance)))
        return AGES_ERR_INVALID_ARG;
    const FoliageSet* s = find_set(ctx, handle);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    *out_count = s->items.size();
    if (!s->items.empty() && (!out_instances->data || out_instances->count < s->items.size()))
        return AGES_ERR_BUFFER_TOO_SMALL;
    auto* out = static_cast<ages_terrain_foliage_instance*>(out_instances->data);
    for (uint32_t i = 0; i < s->items.size(); ++i) out[i] = s->items[i].instance;
    return AGES_OK;
}

ages_result AGES_CALL b_foliage_cull_range(ages_plugin_ctx* ctx, ages_terrain_foliage_set handle,
                                           const ages_terrain_view_params* params, uint32_t begin, uint32_t end,
                                           uint32_t stride, uint32_t* out_indices, uint32_t* out_counts)
{
    if (!ctx || !params || params->size != sizeof(*params) || params->version != AGES_TERRAIN_VIEW_PARAMS_VERSION
        || params->frustum_plane_count > 6u || !out_indices || !out_counts)
        return AGES_ERR_INVALID_ARG;
    const FoliageSet* s = find_set(ctx, handle);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    if (begin > end || end > s->cells.size() || stride < s->max_per_cell) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = begin; i < end; ++i) {
        const FoliageCell& cell = s->cells[i];
        uint32_t* out = out_indices + size_t(i) * stride;
        uint32_t n = 0;
        if (sphere_visible(*params, cell.center, cell.radius)) {
            for (uint32_t k = cell.first; k < cell.first + cell.count; ++k) {
                const ages_terrain_foliage_instance& item = s->items[k].instance;
                const float far = s->types[item.type].cull_end_distance;
                if (far > 0.0f) {
                    const ages_vec3 d = dmath::sub(item.transform.pos, params->position);
                    if (dmath::dot(d, d) > far * far) continue;
                }
                out[n++] = k;
            }
        }
        out_counts[i] = n;
    }
    return AGES_OK;
}

// ---- hooks -----------------------------------------------------------------------

void vegetation_on_terrain_destroy(ages_plugin_ctx* ctx, Terrain& terrain)
{
    grass_free(ctx, terrain);
    FoliageState* f = ctx->foliage;
    if (!f) return;
    for (uint32_t i = f->pool.size(); i-- > 0u;)
        if (f->sets[f->pool.index_at(i)]->terrain == terrain.id) destroy_set(ctx, f->pool.id_at(i));
}

void vegetation_shutdown(ages_plugin_ctx* ctx)
{
    FoliageState* f = ctx->foliage;
    if (!f) return;
    for (FoliageSet* s : f->sets) ctx->host.destroy(s);
    ctx->host.destroy(f);
    ctx->foliage = nullptr;
}

void vegetation_reset(ages_plugin_ctx* ctx) { vegetation_shutdown(ctx); }

bool vegetation_save(ages_plugin_ctx* ctx, BlobWriter& w)
{
    if (!grass_save(ctx, w)) return false;
    const FoliageState* f = ctx->foliage;
    if (!f) return w.ok();
    w.begin_chunk(kChunkFoliage, 1, AGES_CHUNK_REQUIRED);
    if (!f->pool.save(w)) return false;
    for (uint32_t i = 0; i < f->pool.size(); ++i) {
        const FoliageSet& s = *f->sets[f->pool.index_at(i)];
        const uint32_t n = s.items.size();
        w.put(s.terrain);
        w.put(s.cell_size);
        w.put(s.type_count);
        w.put(s.next_id);
        w.put(s.content_version);
        w.put(n);
        w.write(s.types.data(), uint64_t(s.type_count) * sizeof(ages_terrain_foliage_type_desc));
        for (const FoliageItem& item : s.items) w.put(item.instance);
    }
    w.end_chunk();
    return w.ok();
}

namespace {

ages_result load_set(ages_plugin_ctx* ctx, BlobReader& r, FoliageSet& s)
{
    uint32_t n = 0;
    ages_result res = r.get(&s.terrain);
    if (res == AGES_OK) res = r.get(&s.cell_size);
    if (res == AGES_OK) res = r.get(&s.type_count);
    if (res == AGES_OK) res = r.get(&s.next_id);
    if (res == AGES_OK) res = r.get(&s.content_version);
    if (res == AGES_OK) res = r.get(&n);
    if (res != AGES_OK) return res;
    if (!find_terrain(ctx, ages_terrain_inst{s.terrain}) || !(s.cell_size > 0.0f) || !finite(s.cell_size)
        || s.type_count == 0u || s.type_count > AGES_TERRAIN_MAX_FOLIAGE_TYPES || n > AGES_TERRAIN_MAX_FOLIAGE_INSTANCES)
        return AGES_ERR_CORRUPT_DATA;
    res = r.read_array(&s.types, s.type_count);
    if (res != AGES_OK) return res;
    if (!valid_types(s.types.data(), s.type_count)
        || uint64_t(n) * sizeof(ages_terrain_foliage_instance) > r.remaining())
        return AGES_ERR_CORRUPT_DATA;
    if (!s.items.reserve(n) || !s.cells.reserve(n)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < n; ++i) {
        FoliageItem item{};
        res = r.get(&item.instance);
        if (res != AGES_OK) return res;
        if (item.instance.type >= s.type_count || item.instance.id == 0u) return AGES_ERR_CORRUPT_DATA;
        item.cell = cell_key(ctx->space, s.cell_size, item.instance.transform.pos);
        s.items.push(item);
    }
    rebuild(s);
    return AGES_OK;
}

} // namespace

ages_result vegetation_load_chunk(ages_plugin_ctx* ctx, BlobReader& r, const ages_state_chunk& chunk)
{
    if (chunk.tag == AGES_FOURCC('T', 'R', 'N', 'G'))
        return chunk.version == 1u ? grass_load(ctx, r) : AGES_ERR_VERSION;
    if (chunk.tag != kChunkFoliage) return AGES_ERR_NOT_FOUND;
    if (chunk.version != 1u) return AGES_ERR_VERSION;
    vegetation_shutdown(ctx);
    FoliageState* f = ensure_state(ctx);
    if (!f) return AGES_ERR_OUT_OF_MEMORY;
    ages_result res = f->pool.load(r);
    if (res != AGES_OK) return res;
    if (f->pool.slot_count() > kMaxSets) res = AGES_ERR_CORRUPT_DATA;
    else if (!f->sets.resize(f->pool.slot_count())) res = AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; res == AGES_OK && i < f->pool.size(); ++i) {
        FoliageSet* s = new_set(ctx);
        if (!s) {
            res = AGES_ERR_OUT_OF_MEMORY;
            break;
        }
        f->sets[f->pool.index_at(i)] = s;
        res = load_set(ctx, r, *s);
    }
    // A live id without a set must not survive a failed load.
    if (res != AGES_OK) vegetation_shutdown(ctx);
    return res;
}

} // namespace ages::terrain
