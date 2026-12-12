// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Surface queries and the heightfield raycast, on the LOD 0 triangles.
#include "terrain_core.hpp"

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_terrain_epic.h"

namespace ages::terrain {
namespace {

float height_of(const Grid& g, uint32_t x, uint32_t y)
{
    return ages_terrain_epic_local_height(g.heights[size_t(y) * g.grid_x + x], g.layout.height_step);
}

// Local position -> cell and fraction. False outside the grid (or NaN).
bool locate(const Grid& g, float right, float forward, uint32_t* qx, uint32_t* qy, float* u, float* v)
{
    const float sx = right / g.layout.spacing_right, sy = forward / g.layout.spacing_forward;
    if (!(sx >= 0.0f && sy >= 0.0f && sx <= float(g.grid_x - 1u) && sy <= float(g.grid_y - 1u))) return false;
    *qx = uint32_t(sx) < g.grid_x - 2u ? uint32_t(sx) : g.grid_x - 2u;
    *qy = uint32_t(sy) < g.grid_y - 2u ? uint32_t(sy) : g.grid_y - 2u;
    *u = sx - float(*qx);
    *v = sy - float(*qy);
    return true;
}

uint32_t dominant_at(const Grid& g, uint32_t x, uint32_t y)
{
    uint32_t layer = AGES_TERRAIN_NO_LAYER, best = 0;
    const size_t s = size_t(y) * g.grid_x + x, plane = size_t(g.grid_x) * g.grid_y;
    for (uint32_t i = 0; i < g.layer_count; ++i) {
        if (g.weights[i * plane + s] > best) {
            best = g.weights[i * plane + s];
            layer = i;
        }
    }
    return layer;
}

struct V3 { float x, y, z; };
V3 sub(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float dot3(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// Front-face ray/triangle test in the local frame; the front is the up side.
bool hit_triangle(V3 o, V3 d, V3 a, V3 b, V3 c, float* t, V3* normal)
{
    const V3 e1 = sub(b, a), e2 = sub(c, a);
    V3 n = cross(e1, e2);
    if (n.z < 0.0f) n = {-n.x, -n.y, -n.z};
    if (!(dot3(d, n) < 0.0f)) return false;
    const V3 p = cross(d, e2);
    const float det = dot3(e1, p);
    if (det > -1.0e-12f && det < 1.0e-12f) return false;
    const float inv = 1.0f / det;
    const V3 s = sub(o, a);
    const float u = dot3(s, p) * inv;
    const V3 q = cross(s, e1);
    const float v = dot3(d, q) * inv;
    const float slack = 1.0e-5f;
    if (u < -slack || v < -slack || u + v > 1.0f + slack) return false;
    *t = dot3(e2, q) * inv;
    *normal = n;
    return *t >= 0.0f;
}

// Narrow [t0, t1] to the part of o + t d inside [0, size].
bool clip_axis(float o, float d, float size, float* t0, float* t1)
{
    if (d == 0.0f) return o >= 0.0f && o <= size;
    float a = -o / d, b = (size - o) / d;
    if (a > b) {
        const float swap = a;
        a = b;
        b = swap;
    }
    if (a > *t0) *t0 = a;
    if (b < *t1) *t1 = b;
    return *t0 <= *t1;
}

void raycast_one(const ages_space& space, const Terrain& t, const ages_terrain_ray& ray, ages_terrain_hit* out)
{
    *out = ages_terrain_hit{};
    if (!finite_v(ray.origin) || !finite_v(ray.direction) || !(ray.max_distance >= 0.0f)) return;
    const Grid& g = t.grid;
    const ages_vec3 lo = to_local(space, t.origin, ray.origin);
    const ages_vec3 ld = to_local(space, ages_vec3{0, 0, 0}, ray.direction);
    const V3 o{lo.x, lo.y, lo.z}, d{ld.x, ld.y, ld.z};
    const float sr = g.layout.spacing_right, sf = g.layout.spacing_forward;
    float t0 = 0.0f, t1 = ray.max_distance;
    if (!clip_axis(o.x, d.x, float(g.grid_x - 1u) * sr, &t0, &t1)) return;
    if (!clip_axis(o.y, d.y, float(g.grid_y - 1u) * sf, &t0, &t1)) return;

    const auto cell_of = [](float p, float spacing, uint32_t samples) {
        const float s = p / spacing;
        const int32_t last = int32_t(samples) - 2;
        const int32_t c = s > 0.0f ? (s < float(last) ? int32_t(s) : last) : 0;
        return c;
    };
    int32_t qx = cell_of(o.x + d.x * t0, sr, g.grid_x), qy = cell_of(o.y + d.y * t0, sf, g.grid_y);
    const int32_t step_x = d.x > 0.0f ? 1 : -1, step_y = d.y > 0.0f ? 1 : -1;
    for (uint32_t guard = 0; guard < g.grid_x + g.grid_y + 4u; ++guard) {
        if (qx < 0 || qy < 0 || qx > int32_t(g.grid_x) - 2 || qy > int32_t(g.grid_y) - 2) return;
        if (!g.visibility || g.visibility[size_t(qy) * g.grid_x + size_t(qx)] <= AGES_TERRAIN_HOLE_THRESHOLD) {
            const uint32_t x = uint32_t(qx), y = uint32_t(qy);
            const V3 p00{float(x) * sr, float(y) * sf, height_of(g, x, y)};
            const V3 p10{float(x + 1) * sr, float(y) * sf, height_of(g, x + 1, y)};
            const V3 p01{float(x) * sr, float(y + 1) * sf, height_of(g, x, y + 1)};
            const V3 p11{float(x + 1) * sr, float(y + 1) * sf, height_of(g, x + 1, y + 1)};
            float best = ray.max_distance, hit_t;
            V3 normal{0, 0, 1}, n;
            bool found = false;
            if (hit_triangle(o, d, p00, p11, p10, &hit_t, &n) && hit_t <= best) {
                best = hit_t;
                normal = n;
                found = true;
            }
            if (hit_triangle(o, d, p00, p01, p11, &hit_t, &n) && hit_t <= best) {
                best = hit_t;
                normal = n;
                found = true;
            }
            if (found) {
                const float inv = 1.0f / dmath::sqrt(dot3(normal, normal));
                out->position = to_world(space, t.origin, o.x + d.x * best, o.y + d.y * best, o.z + d.z * best);
                out->normal = to_world(space, ages_vec3{0, 0, 0}, normal.x * inv, normal.y * inv, normal.z * inv);
                out->distance = best;
                out->flags = AGES_TERRAIN_HIT;
                return;
            }
        }
        const float next_x = d.x != 0.0f ? (float(qx + (step_x > 0)) * sr - o.x) / d.x : 3.0e38f;
        const float next_y = d.y != 0.0f ? (float(qy + (step_y > 0)) * sf - o.y) / d.y : 3.0e38f;
        const float next = next_x < next_y ? next_x : next_y;
        if (next > t1) return;
        if (next_x < next_y) qx += step_x;
        else qy += step_y;
    }
}

} // namespace

bool surface_at(const Grid& g, float right, float forward, float* out_height, ages_vec3* out_normal)
{
    uint32_t x, y;
    float u, v;
    if (!locate(g, right, forward, &x, &y, &u, &v)) return false;
    const float h00 = height_of(g, x, y), h10 = height_of(g, x + 1, y);
    const float h01 = height_of(g, x, y + 1), h11 = height_of(g, x + 1, y + 1);
    float dr, df;
    if (u >= v) { // triangle (00, 11, 10)
        *out_height = h00 + (h10 - h00) * u + (h11 - h10) * v;
        dr = (h10 - h00) / g.layout.spacing_right;
        df = (h11 - h10) / g.layout.spacing_forward;
    } else { // triangle (00, 01, 11)
        *out_height = h00 + (h11 - h01) * u + (h01 - h00) * v;
        dr = (h11 - h01) / g.layout.spacing_right;
        df = (h01 - h00) / g.layout.spacing_forward;
    }
    const float inv = 1.0f / dmath::sqrt(dr * dr + df * df + 1.0f);
    *out_normal = ages_vec3{-dr * inv, -df * inv, inv};
    return true;
}

float weight_at(const Grid& g, uint32_t layer, float right, float forward)
{
    uint32_t x, y;
    float u, v;
    if (layer >= g.layer_count || !locate(g, right, forward, &x, &y, &u, &v)) return 0.0f;
    const uint8_t* w = g.weights + size_t(layer) * g.grid_x * g.grid_y + size_t(y) * g.grid_x + x;
    const float a = float(w[0]) + (float(w[1]) - float(w[0])) * u;
    const float b = float(w[g.grid_x]) + (float(w[g.grid_x + 1]) - float(w[g.grid_x])) * u;
    return (a + (b - a) * v) / 255.0f;
}

bool hole_at(const Grid& g, float right, float forward)
{
    uint32_t x, y;
    float u, v;
    if (!g.visibility || !locate(g, right, forward, &x, &y, &u, &v)) return false;
    return g.visibility[size_t(y) * g.grid_x + x] > AGES_TERRAIN_HOLE_THRESHOLD;
}

ages_result AGES_CALL a_sample_range(ages_plugin_ctx* ctx, ages_terrain_inst handle, const ages_vec3* points,
                                     uint32_t begin, uint32_t end, ages_terrain_sample* out)
{
    if (!ctx || !points || !out || begin > end) return AGES_ERR_INVALID_ARG;
    const Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    const ages_space& s = ctx->space;
    for (uint32_t i = begin; i < end; ++i) {
        const ages_vec3 local = to_local(s, t->origin, points[i]);
        float height = 0.0f;
        ages_vec3 n{0, 0, 1};
        if (!surface_at(t->grid, local.x, local.y, &height, &n)) {
            out[i] = ages_terrain_sample{points[i], 0u, s.up, AGES_TERRAIN_NO_LAYER};
            continue;
        }
        uint32_t flags = AGES_TERRAIN_SAMPLE_INSIDE;
        if (hole_at(t->grid, local.x, local.y)) flags |= AGES_TERRAIN_SAMPLE_HOLE;
        const uint32_t x = uint32_t(local.x / t->grid.layout.spacing_right + 0.5f);
        const uint32_t y = uint32_t(local.y / t->grid.layout.spacing_forward + 0.5f);
        out[i].position = to_world(s, t->origin, local.x, local.y, height);
        out[i].flags = flags;
        out[i].normal = to_world(s, ages_vec3{0, 0, 0}, n.x, n.y, n.z);
        out[i].layer = dominant_at(t->grid, x < t->grid.grid_x ? x : t->grid.grid_x - 1u,
                                   y < t->grid.grid_y ? y : t->grid.grid_y - 1u);
    }
    return AGES_OK;
}

ages_result AGES_CALL a_raycast_range(ages_plugin_ctx* ctx, ages_terrain_inst handle, const ages_terrain_ray* rays,
                                      uint32_t begin, uint32_t end, ages_terrain_hit* out)
{
    if (!ctx || !rays || !out || begin > end) return AGES_ERR_INVALID_ARG;
    const Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    for (uint32_t i = begin; i < end; ++i) raycast_one(ctx->space, *t, rays[i], &out[i]);
    return AGES_OK;
}

} // namespace ages::terrain
