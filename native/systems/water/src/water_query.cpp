// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Which bodies cover a point, the query across them, the info grid and the GPU
// data. The rules that turn a BodyHit into a sample are in epic/.
#include "water_internal.hpp"

namespace ages {
namespace water {

namespace {

constexpr uint32_t kQueryFlags =
    AGES_WATER_QUERY_WAVES | AGES_WATER_QUERY_SIMPLE_WAVES | AGES_WATER_QUERY_IGNORE_EXCLUSIONS;
constexpr uint32_t kMaxQueryCount = 1u << 22;
constexpr uint32_t kMaxInfoSide = 8192;

// Even-odd rule over a closed polygon of n points; xy(i) fills point i.
template <class Get>
bool inside_polygon(uint32_t n, float px, float py, Get xy)
{
    bool inside = false;
    float ax, ay;
    xy(n - 1, ax, ay);
    for (uint32_t i = 0; i < n; ++i) {
        float bx, by;
        xy(i, bx, by);
        if ((by > py) != (ay > py) && px < (ax - bx) * (py - by) / (ay - by) + bx) inside = !inside;
        ax = bx;
        ay = by;
    }
    return inside;
}

bool in_outline(const Body& b, float x, float y)
{
    const Spline& s = b.spline;
    if (x < s.min_x || x > s.max_x || y < s.min_y || y > s.max_y) return false;
    return inside_polygon(s.vertices.size() - 1, x, y, [&](uint32_t i, float& ox, float& oy) {
        ox = s.vertices[i].x;
        oy = s.vertices[i].y;
    });
}

bool in_island(const Body& b, float x, float y)
{
    uint32_t first = 0;
    for (uint32_t i = 0; i < b.island_counts.size(); ++i) {
        const float* pts = b.island_xy.data() + 2 * size_t(first);
        if (inside_polygon(b.island_counts[i], x, y, [&](uint32_t k, float& ox, float& oy) {
                ox = pts[2 * k];
                oy = pts[2 * k + 1];
            }))
            return true;
        first += b.island_counts[i];
    }
    return false;
}

bool in_zone(const Frame& frame, const World& w, float x, float y)
{
    if (!w.has_surface) return true;
    const float dx = x - dmath::dot(w.surface_desc.center, frame.forward);
    const float dy = y - dmath::dot(w.surface_desc.center, frame.right);
    const float far = w.surface_desc.far_extent;
    return dx >= -w.surface_desc.half_extent_forward - far && dx <= w.surface_desc.half_extent_forward + far &&
           dy >= -w.surface_desc.half_extent_right - far && dy <= w.surface_desc.half_extent_right + far;
}

bool excluded(const World& w, ages_water_body body, const ages_vec3& p)
{
    for (uint32_t i = 0; i < w.exclusions.size(); ++i) {
        const ages_water_exclusion& e = w.exclusions[i];
        if (e.body.id != AGES_NULL_ID && e.body.id != body.id) continue;
        const ages_vec3 local =
            dmath::quat_rotate(dmath::quat_conjugate(dmath::quat_normalize(e.rotation)), dmath::sub(p, e.center));
        if (__builtin_fabsf(local.x) <= e.half_extents.x && __builtin_fabsf(local.y) <= e.half_extents.y && // AGES-AXIS-OK: box space
            __builtin_fabsf(local.z) <= e.half_extents.z)                                                   // AGES-AXIS-OK: box space
            return true;
    }
    return false;
}

// False when the body has no water at this place.
bool body_hit(const ages_plugin_ctx& ctx, const World& w, ages_water_body id, const Body& b, const ages_vec3& p,
              uint32_t flags, BodyHit& hit, SplineClosest& near)
{
    const Frame& f = ctx.frame;
    const float x = dmath::dot(p, f.forward), y = dmath::dot(p, f.right);
    const bool river = b.desc.type == AGES_WATER_BODY_RIVER;
    if (river) {
        const float r = b.max_half_width;
        if (x < b.spline.min_x - r || x > b.spline.max_x + r || y < b.spline.min_y - r || y > b.spline.max_y + r)
            return false;
        spline_closest(b.spline, f, p, near);
        if (near.plane_distance > near.width * 0.5f) return false;
    } else {
        const bool inside = in_outline(b, x, y);
        if (b.desc.type == AGES_WATER_BODY_LAKE ? !inside : (inside || !in_zone(f, w, x, y))) return false;
    }
    if (in_island(b, x, y)) return false;
    if (!river) spline_closest(b.spline, f, p, near);

    hit = BodyHit();
    hit.type = b.desc.type;
    hit.point_height = dmath::dot(p, f.up);
    hit.plane_height = river ? dmath::dot(near.position, f.up) + b.desc.height_offset : b.flat_height;
    hit.plane_normal = river ? near.up : f.up;
    hit.spline_depth = near.depth;
    hit.flow = dmath::scale(near.direction, near.velocity);
    const Terrain* terrain = b.desc.terrain_id ? find_terrain(&ctx, b.desc.terrain_id) : nullptr;
    hit.has_terrain = terrain && terrain_height(*terrain, f, p, hit.terrain_height) ? 1 : 0;
    hit.ocean_fallback_depth = b.desc.ocean_fallback_depth;
    hit.fixed_depth = b.desc.fixed_depth;
    hit.target_wave_mask_depth = b.desc.target_wave_mask_depth;
    hit.excluded = !(flags & AGES_WATER_QUERY_IGNORE_EXCLUSIONS) && excluded(w, id, p) ? 1 : 0;
    hit.has_waves = b.waves.size() ? 1 : 0;
    hit.waves.waves = b.waves.data();
    hit.waves.count = b.waves.size();
    hit.waves.max_height = b.max_wave_height;
    return true;
}

} // namespace

void sample_world(const void* self, const ages_vec3& position, double time, uint32_t query_flags, ages_water_sample& out,
                  RiverInfo* river)
{
    const SampleContext& s = *static_cast<const SampleContext*>(self);
    const ages_plugin_ctx& ctx = *s.ctx;
    const World& w = *s.world;
    out = ages_water_sample();
    out.normal = ctx.frame.up;
    if (river) *river = RiverInfo();

    bool found = false;
    int32_t best_priority = 0;
    for (uint32_t i = 0; i < w.bodies.size(); ++i) {
        const Body& b = *w.body_data[w.bodies.index_at(i)];
        if (b.desc.flags & AGES_WATER_BODY_DISABLED) continue;
        const ages_water_body id = {w.bodies.id_at(i)};
        BodyHit hit;
        SplineClosest near;
        if (!body_hit(ctx, w, id, b, position, query_flags, hit, near)) continue;
        ages_water_sample candidate = ages_water_sample();
        evaluate_body(ctx.frame, position, hit, time, query_flags, candidate);
        candidate.body = id;
        // Greatest immersion wins; ties by priority, then by id order.
        if (found && !(candidate.immersion > out.immersion ||
                       (candidate.immersion == out.immersion && b.desc.priority > best_priority)))
            continue;
        found = true;
        best_priority = b.desc.priority;
        out = candidate;
        if (river) {
            *river = RiverInfo();
            if (b.desc.type == AGES_WATER_BODY_RIVER) {
                river->is_river = 1;
                river->spline_point = near.position;
                river->spline_direction = near.direction;
                river->speed = near.velocity;
            }
        }
    }
}

ages_result AGES_CALL query(ages_plugin_ctx* ctx, ages_water_world world, double time, const ages_vec3* positions,
                            uint32_t count, uint32_t flags, ages_water_sample* out)
{
    if (!ctx || (count && (!positions || !out)) || count > kMaxQueryCount || (flags & ~kQueryFlags) || !finite(time))
        return AGES_ERR_INVALID_ARG;
    const World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    for (uint32_t i = 0; i < count; ++i)
        if (!finite(positions[i])) return AGES_ERR_INVALID_ARG;
    const SampleContext s = {ctx, w};
    for (uint32_t i = 0; i < count; ++i) sample_world(&s, positions[i], time, flags, out[i], nullptr);
    return AGES_OK;
}

ages_result AGES_CALL gpu_data(ages_plugin_ctx* ctx, ages_water_world world, ages_water_gpu_body* bodies,
                               uint32_t body_capacity, uint32_t* body_count, ages_water_gpu_wave* waves,
                               uint32_t wave_capacity, uint32_t* wave_count)
{
    if (!ctx || !body_count || !wave_count || (body_capacity && !bodies) || (wave_capacity && !waves))
        return AGES_ERR_INVALID_ARG;
    const World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    uint32_t total = 0;
    for (uint32_t i = 0; i < w->bodies.size(); ++i) total += w->body_data[w->bodies.index_at(i)]->waves.size();
    *body_count = w->bodies.size();
    *wave_count = total;
    if (body_capacity < w->bodies.size() || wave_capacity < total) return AGES_ERR_BUFFER_TOO_SMALL;

    uint32_t at = 0;
    for (uint32_t i = 0; i < w->bodies.size(); ++i) {
        const Body& b = *w->body_data[w->bodies.index_at(i)];
        ages_water_gpu_body g = {};
        g.wave_first = at;
        g.wave_count = b.waves.size();
        g.target_wave_mask_depth = b.desc.target_wave_mask_depth;
        g.max_wave_height = b.max_wave_height;
        g.surface_height = b.flat_height;
        g.type = b.desc.type;
        g.fixed_depth = b.desc.fixed_depth;
        bodies[i] = g;
        for (uint32_t k = 0; k < b.waves.size(); ++k) {
            const Wave& v = b.waves[k];
            ages_water_gpu_wave gw = {};
            gw.dir_x = v.dir_x;
            gw.dir_y = v.dir_y;
            gw.wavelength = v.wavelength;
            gw.amplitude = v.amplitude;
            gw.steepness = v.steepness;
            gw.angular_speed = v.omega;
            waves[at++] = gw;
        }
    }
    return AGES_OK;
}

ages_result AGES_CALL info_bake_range(ages_plugin_ctx* ctx, ages_water_world world, const ages_water_info_desc* desc,
                                      uint32_t first, uint32_t count, ages_water_info_texel* texels)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_struct(desc, AGES_WATER_INFO_DESC_VERSION);
    if (r != AGES_OK) return r;
    if (!finite(desc->corner) || !finite(desc->texel_size) || !(desc->texel_size > 0.0f) || desc->width == 0 ||
        desc->height == 0 || desc->width > kMaxInfoSide || desc->height > kMaxInfoSide || (count && !texels))
        return AGES_ERR_INVALID_ARG;
    const uint32_t total = desc->width * desc->height;
    if (first > total || count > total - first) return AGES_ERR_INVALID_ARG;
    const World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;

    const Frame& f = ctx->frame;
    const SampleContext s = {ctx, w};
    for (uint32_t i = first; i < first + count; ++i) {
        const float cx = (float(i % desc->width) + 0.5f) * desc->texel_size;
        const float cy = (float(i / desc->width) + 0.5f) * desc->texel_size;
        const ages_vec3 p =
            dmath::add(desc->corner, dmath::add(dmath::scale(f.right, cx), dmath::scale(f.forward, cy)));
        ages_water_sample sample;
        sample_world(&s, p, 0.0, 0, sample, nullptr);
        ages_water_info_texel t = {};
        t.body_index = -1;
        if ((sample.flags & AGES_WATER_SAMPLE_HAS_BODY) && !(sample.flags & AGES_WATER_SAMPLE_EXCLUDED)) {
            t.surface_height = sample.plane_height;
            t.depth = sample.depth;
            t.flow_forward = dmath::dot(sample.velocity, f.forward);
            t.flow_right = dmath::dot(sample.velocity, f.right);
            t.body_index = int32_t(w->body_data[HandlePool::index(sample.body.id)]->dense_index);
            t.coverage = 1.0f;
        }
        texels[i] = t;
    }
    return AGES_OK;
}

} // namespace water
} // namespace ages
