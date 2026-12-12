// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Landscape/Private/LandscapeGrass.cpp (FGrassBuilderBase, FAsyncGrassBuilder)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <cstddef>

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_terrain_epic.h"

namespace {

using ages::dmath::sqrt;

constexpr float kTwoPi = 6.28318530717958647692f;

struct Pos { float x, y, z; };

float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }

// Radical inverse of `index` in `base`.
float halton(uint32_t index, uint32_t base)
{
    const float inverse = 1.0f / float(base);
    float result = 0.0f, fraction = inverse;
    while (index > 0u) {
        result += float(index % base) * fraction;
        index /= base;
        fraction *= inverse;
    }
    return result;
}

// Weight (bilinear) and height (on the quad's two triangles) at a local position.
void sample(const ages_terrain_epic_grass_input& in, float right, float forward, Pos* pos, float* weight, float normal[3])
{
    const float tx = right / in.spacing_right, ty = forward / in.spacing_forward;
    int32_t x1 = int32_t(tx), y1 = int32_t(ty);
    if (float(x1) > tx) --x1;
    if (float(y1) > ty) --y1;
    const float u = tx - float(x1), v = ty - float(y1);
    const auto clamp_index = [](int32_t i, uint32_t n) { return uint32_t(i < 0 ? 0 : (i > int32_t(n) - 1 ? int32_t(n) - 1 : i)); };
    const uint32_t ix1 = clamp_index(x1, in.grid_x), ix2 = clamp_index(u > 0.0f ? x1 + 1 : x1, in.grid_x);
    const uint32_t iy1 = clamp_index(y1, in.grid_y), iy2 = clamp_index(v > 0.0f ? y1 + 1 : y1, in.grid_y);
    const size_t s11 = size_t(iy1) * in.grid_x + ix1, s21 = size_t(iy1) * in.grid_x + ix2;
    const size_t s12 = size_t(iy2) * in.grid_x + ix1, s22 = size_t(iy2) * in.grid_x + ix2;

    const float w11 = float(in.weights[s11]) / 255.0f, w21 = float(in.weights[s21]) / 255.0f;
    const float w12 = float(in.weights[s12]) / 255.0f, w22 = float(in.weights[s22]) / 255.0f;
    const float wa = w11 + (w21 - w11) * u, wb = w12 + (w22 - w12) * u;
    *weight = wa + (wb - wa) * v;
    if (in.visibility && in.visibility[s11] > AGES_TERRAIN_HOLE_THRESHOLD) *weight = 0.0f;

    const float h11 = ages_terrain_epic_local_height(in.heights[s11], in.height_step);
    const float h21 = ages_terrain_epic_local_height(in.heights[s21], in.height_step);
    const float h12 = ages_terrain_epic_local_height(in.heights[s12], in.height_step);
    const float h22 = ages_terrain_epic_local_height(in.heights[s22], in.height_step);
    float dr, df;
    pos->x = right;
    pos->y = forward;
    if (u < v) {
        pos->z = h11 * (1.0f - v) + h22 * u + h12 * (v - u);
        dr = (h22 - h12) / in.spacing_right;
        df = (h12 - h11) / in.spacing_forward;
    } else {
        pos->z = h11 * (1.0f - u) + h22 * v + h21 * (u - v);
        dr = (h21 - h11) / in.spacing_right;
        df = (h22 - h21) / in.spacing_forward;
    }
    if (normal && (u == 0.0f || v == 0.0f)) { // UE's triangle is degenerate there: up
        normal[0] = normal[1] = 0.0f;
        normal[2] = 1.0f;
    } else if (normal) {
        if (u == v) { // UE takes the other triangle on the diagonal
            dr = (h22 - h12) / in.spacing_right;
            df = (h12 - h11) / in.spacing_forward;
        }
        const float inv = 1.0f / sqrt(dr * dr + df * df + 1.0f);
        normal[0] = -dr * inv;
        normal[1] = -df * inv;
        normal[2] = inv;
    }
}

bool excluded(const ages_terrain_epic_grass_input& in, const Pos& p)
{
    for (uint32_t i = 0; i < in.exclusion_count; ++i) {
        const ages_terrain_box& b = in.exclusions[i];
        if (p.x > b.min.x && p.x < b.max.x && p.y > b.min.y && p.y < b.max.y && p.z > b.min.z && p.z < b.max.z) return true;
    }
    return false;
}

bool keeps(const ages_terrain_epic_grass_input& in, float weight, const Pos& p, ages_terrain_epic_random* r)
{
    const ages_terrain_grass_variety& v = *in.variety;
    return weight > v.allowed_weight_min && weight <= v.allowed_weight_max
        && weight >= ages_terrain_epic_random_fraction(r) && !excluded(in, p);
}

float lerp_range(float lo, float hi, float a) { return lo + (hi - lo) * a; }

float fixed_scale(float lo, float hi) { return lo > 0.0f && hi - lo < 1.0e-4f && lo - hi < 1.0e-4f ? lo : 1.0f; }

// Draws scale then yaw, in UE's order.
void place(const ages_terrain_epic_grass_input& in, const Pos& p, const float normal[3], float weight,
           ages_terrain_epic_random* r, ages_terrain_epic_placement* out)
{
    const ages_terrain_grass_variety& v = *in.variety;
    const int32_t mode = v.scaling;
    const bool vary_r = v.scale_right_max != v.scale_right_min, vary_f = v.scale_forward_max != v.scale_forward_min;
    const bool vary_u = v.scale_up_max != v.scale_up_min;
    const bool random_scale = mode == AGES_TERRAIN_SCALING_UNIFORM ? vary_r
        : (mode == AGES_TERRAIN_SCALING_FREE ? (vary_r || vary_f || vary_u) : (vary_r || vary_u));
    float s[3];
    if (random_scale) {
        float factor = 1.0f;
        if (v.flags & AGES_TERRAIN_GRASS_WEIGHT_LIMITS_SCALE) {
            const float a = v.max_scale_weight_attenuation;
            factor = a < 1.0f ? clamp01((weight - a) / (1.0f - a)) : 0.0f;
        }
        s[0] = lerp_range(v.scale_right_min, v.scale_right_max, ages_terrain_epic_random_fraction(r) * factor);
        s[1] = s[2] = s[0];
        if (mode == AGES_TERRAIN_SCALING_FREE)
            s[1] = lerp_range(v.scale_forward_min, v.scale_forward_max, ages_terrain_epic_random_fraction(r) * factor);
        if (mode != AGES_TERRAIN_SCALING_UNIFORM)
            s[2] = lerp_range(v.scale_up_min, v.scale_up_max, ages_terrain_epic_random_fraction(r) * factor);
    } else {
        s[0] = fixed_scale(v.scale_right_min, v.scale_right_max);
        s[1] = fixed_scale(v.scale_forward_min, v.scale_forward_max);
        s[2] = fixed_scale(v.scale_up_min, v.scale_up_max);
        if (mode == AGES_TERRAIN_SCALING_UNIFORM) s[1] = s[2] = s[0];
        if (mode == AGES_TERRAIN_SCALING_LOCK_RF) s[1] = s[0];
    }
    out->yaw = (v.flags & AGES_TERRAIN_GRASS_RANDOM_ROTATION) ? ages_terrain_epic_random_fraction(r) * kTwoPi : 0.0f;
    out->position[0] = p.x;
    out->position[1] = p.y;
    out->position[2] = p.z;
    for (int i = 0; i < 3; ++i) {
        out->scale[i] = s[i];
        out->normal[i] = normal[i];
    }
}

} // namespace

void ages_terrain_epic_grass_layout(float extent_right_m, float extent_forward_m, float density_per_100m2,
                                    uint32_t* out_sqrt_subsections, uint32_t* out_sqrt_max_per_cell)
{
    const float count = extent_right_m * extent_forward_m * density_per_100m2 / 100.0f;
    float side = sqrt(count > 0.0f ? count : 0.0f);
    if (!(side < 65536.0f)) side = 65536.0f;
    uint32_t total = uint32_t(side);
    if (float(total) < side) ++total;
    uint32_t subsections = (total + 255u) / 256u; // sqrt(MAX_PER_COMPONENT)
    subsections = subsections < 1u ? 1u : (subsections > 16u ? 16u : subsections);
    uint32_t per_cell = total / subsections;
    if (per_cell > 1024u) per_cell = 1024u;
    *out_sqrt_subsections = subsections;
    *out_sqrt_max_per_cell = per_cell;
}

uint32_t ages_terrain_epic_grass_build(const ages_terrain_epic_grass_input* input,
                                       ages_terrain_epic_placement* out, uint32_t capacity)
{
    const ages_terrain_epic_grass_input& in = *input;
    const ages_terrain_grass_variety& v = *in.variety;
    const uint32_t n = in.sqrt_max;
    if (n == 0u || capacity == 0u) return 0u;
    ages_terrain_epic_random r;
    ages_terrain_epic_random_init(&r, in.seed);
    const float div = 1.0f / float(n);
    const bool align = (v.flags & AGES_TERRAIN_GRASS_ALIGN_TO_SURFACE) != 0u;
    const bool triangles = (v.flags & AGES_TERRAIN_GRASS_ALIGN_TO_TRIANGLES) != 0u;
    uint32_t count = 0u;

    if (in.halton_base) {
        for (uint32_t i = 0; i < n * n && count < capacity; ++i) {
            const float x = in.cell_min_right + halton(i + in.halton_base, 2u) * in.cell_extent_right;
            const float y = in.cell_min_forward + halton(i + in.halton_base, 3u) * in.cell_extent_forward;
            Pos p;
            float weight, normal[3] = {0.0f, 0.0f, 1.0f};
            sample(in, x, y, &p, &weight, align ? normal : nullptr);
            if (keeps(in, weight, p, &r)) place(in, p, normal, weight, &r, &out[count++]);
        }
        return count;
    }

    // Jittered grid. Positions are kept: the smooth normal needs neighbours, and
    // the keep draw is only taken when the weight is in range.
    float jitter = v.placement_jitter;
    jitter = jitter > 0.0f ? (jitter < 0.99f ? jitter : 0.99f) : 0.0f;
    const float jitter_x = jitter * div * 0.5f * in.cell_extent_right, jitter_y = jitter * div * 0.5f * in.cell_extent_forward;
    const float origin_x = in.cell_min_right + in.cell_extent_right * div * 0.5f;
    const float origin_y = in.cell_min_forward + in.cell_extent_forward * div * 0.5f;

    float* const stored = in.scratch; // per candidate: x, y, z, weight or -1, normal
    for (uint32_t ix = 0; ix < n; ++ix) {
        for (uint32_t iy = 0; iy < n; ++iy) {
            const float first = ages_terrain_epic_random_fraction(&r);
            const float second = ages_terrain_epic_random_fraction(&r);
            const float x = origin_x + float(ix) * div * in.cell_extent_right + (first * 2.0f - 1.0f) * jitter_x;
            const float y = origin_y + float(iy) * div * in.cell_extent_forward + (second * 2.0f - 1.0f) * jitter_y;
            Pos p;
            float weight, normal[3] = {0.0f, 0.0f, 1.0f};
            sample(in, x, y, &p, &weight, align && triangles ? normal : nullptr);
            float* c = stored + size_t(ix * n + iy) * AGES_TERRAIN_EPIC_GRASS_SCRATCH;
            c[0] = p.x;
            c[1] = p.y;
            c[2] = p.z;
            c[3] = keeps(in, weight, p, &r) ? weight : -1.0f;
            c[4] = normal[0];
            c[5] = normal[1];
            c[6] = normal[2];
        }
    }

    const auto at = [&](uint32_t ix, uint32_t iy) {
        const float* c = stored + size_t(ix * n + iy) * AGES_TERRAIN_EPIC_GRASS_SCRATCH;
        return Pos{c[0], c[1], c[2]};
    };
    for (uint32_t ix = 0; ix < n && count < capacity; ++ix) {
        for (uint32_t iy = 0; iy < n && count < capacity; ++iy) {
            const float* c = stored + size_t(ix * n + iy) * AGES_TERRAIN_EPIC_GRASS_SCRATCH;
            if (c[3] < 0.0f) continue;
            const Pos p = at(ix, iy);
            float normal[3] = {c[4], c[5], c[6]};
            if (align && !triangles) {
                const Pos x1 = ix ? at(ix - 1u, iy) : p, x2 = ix + 1u < n ? at(ix + 1u, iy) : p;
                const Pos y1 = iy ? at(ix, iy - 1u) : p, y2 = iy + 1u < n ? at(ix, iy + 1u) : p;
                const float ax = x1.x - x2.x, ay = x1.y - x2.y, az = x1.z - x2.z;
                const float bx = y1.x - y2.x, by = y1.y - y2.y, bz = y1.z - y2.z;
                const float cx = ay * bz - az * by, cy = az * bx - ax * bz, cz = ax * by - ay * bx;
                const float len = sqrt(cx * cx + cy * cy + cz * cz);
                if (len > 1.0e-12f) {
                    normal[0] = cx / len;
                    normal[1] = cy / len;
                    normal[2] = cz / len;
                }
            }
            place(in, p, normal, c[3], &r, &out[count++]);
            ages_terrain_epic_random_uint(&r); // UE draws one per grid instance (SetInstance)
        }
    }
    return count;
}
