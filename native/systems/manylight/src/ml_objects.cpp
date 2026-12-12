// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Defaults, presets and validation of the caller's blocks.
#include "ml_internal.hpp"

namespace ages {
namespace manylight {
namespace {

float clamp_to(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Unit vector, or false if `v` is too short to have a direction.
bool normalize3(const ages_vec3& v, ages_vec3* out)
{
    const float len_sq = dot3(v, v);
    if (!finite_f(len_sq) || !(len_sq > 1e-12f)) return false;
    *out = scale3(v, 1.0f / sqrtf(len_sq));
    return true;
}

} // namespace

ages_result write_block(void* out, const void* src, uint32_t bytes, uint32_t version)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    uint32_t header[2];
    memcpy(header, out, sizeof(header));
    if (header[0] < sizeof(header)) return AGES_ERR_INVALID_ARG;
    if (header[1] < 1 || header[1] > version) return AGES_ERR_VERSION;
    const uint32_t n = header[0] < bytes ? header[0] & ~3u : bytes;
    memcpy(static_cast<char*>(out) + sizeof(header), static_cast<const char*>(src) + sizeof(header),
           n - sizeof(header));
    return AGES_OK;
}

// The default preset is the ported source's settings; the other two are ours.
void preset_quality(int32_t preset, ages_manylight_quality* out)
{
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = kQualityVersion;
    ages_manylight_epic_quality_defaults(out);
    if (preset == AGES_MANYLIGHT_PRESET_LOW) {
        out->samples_per_pixel = 2;
        out->max_lights_per_cell = 24;
        out->spatial_num_samples = 2;
        out->features &= ~AGES_MANYLIGHT_FEATURE_HARDWARE_RAYS;
    } else if (preset == AGES_MANYLIGHT_PRESET_HIGH) {
        out->downsample_mode = 1;
        out->max_lights_per_cell = 64;
    }
}

void default_light_desc(const ages_space& space, int32_t type, ages_manylight_light_desc* out)
{
    const float per_m = 1.0f / space.meters_per_unit;
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = kLightVersion;
    out->type = type;
    out->flags = AGES_MANYLIGHT_LIGHT_ENABLED | AGES_MANYLIGHT_LIGHT_CAST_SHADOW;
    out->range = 10.0f * per_m;
    out->color.x = out->color.y = out->color.z = 1.0f; // AGES-AXIS-OK: a colour, not an axis
    out->intensity = 100.0f;
    out->direction = scale3(space.up, -1.0f);
    out->tangent = space.right;
    out->spot_inner_angle_rad = 0.43633231f; // 25 degrees
    out->spot_outer_angle_rad = 0.52359878f; // 30 degrees
    out->source_radius = 0.05f * per_m;
    out->rect_width = per_m;
    out->rect_height = per_m;
    out->diffuse_scale = 1.0f;
    out->specular_scale = 1.0f;
    out->layer_mask = 0xFFFFFFFFu;
}

ages_result accept_light(const ages_manylight_light_desc* in, ages_manylight_light_desc* out)
{
    if (!in || in->size < sizeof(*in)) return AGES_ERR_INVALID_ARG;
    if (in->version != kLightVersion) return AGES_ERR_VERSION;
    if (in->type < AGES_MANYLIGHT_TYPE_POINT || in->type > AGES_MANYLIGHT_TYPE_RECT) return AGES_ERR_INVALID_ARG;
    const float scalars[] = {in->range, in->intensity, in->spot_inner_angle_rad, in->spot_outer_angle_rad,
                             in->source_radius, in->source_length, in->rect_width, in->rect_height,
                             in->diffuse_scale, in->specular_scale};
    for (float s : scalars)
        if (!finite_f(s) || s < 0.0f) return AGES_ERR_INVALID_ARG;
    if (!finite3(in->position) || !finite3(in->color) || !finite3(in->direction) || !finite3(in->tangent))
        return AGES_ERR_INVALID_ARG;

    ages_manylight_light_desc d = *in;
    d.size = sizeof(d);
    d.flags &= AGES_MANYLIGHT_LIGHT_ENABLED | AGES_MANYLIGHT_LIGHT_CAST_SHADOW;
    d.color.x = in->color.x < 0.0f ? 0.0f : in->color.x; // AGES-AXIS-OK: a colour
    d.color.y = in->color.y < 0.0f ? 0.0f : in->color.y; // AGES-AXIS-OK: a colour
    d.color.z = in->color.z < 0.0f ? 0.0f : in->color.z; // AGES-AXIS-OK: a colour
    // Only spot and rect lights need axes; a point light may leave them zero.
    const bool needs_axis = d.type != AGES_MANYLIGHT_TYPE_POINT || d.source_length > 0.0f;
    ages_vec3 axis;
    if (normalize3(in->direction, &axis)) d.direction = axis;
    else if (needs_axis) return AGES_ERR_INVALID_ARG;
    ages_vec3 width;
    // Gram-Schmidt: the width axis is kept orthogonal to the direction.
    if (normalize3(sub3(in->tangent, scale3(d.direction, dot3(in->tangent, d.direction))), &width)) d.tangent = width;
    else if (needs_axis) return AGES_ERR_INVALID_ARG;
    d.spot_outer_angle_rad = clamp_to(d.spot_outer_angle_rad, 0.001f, 1.5533430f); // 89 degrees
    d.spot_inner_angle_rad = clamp_to(d.spot_inner_angle_rad, 0.0f, d.spot_outer_angle_rad);
    d._pad0 = 0;
    *out = d;
    return AGES_OK;
}

ages_result accept_quality(const ages_manylight_quality* in, ages_manylight_quality* out)
{
    if (!in || in->size < sizeof(*in)) return AGES_ERR_INVALID_ARG;
    if (in->version != kQualityVersion) return AGES_ERR_VERSION;
    ages_manylight_quality q = *in;
    q.size = sizeof(q);
    ages_manylight_epic_quality_clamp(&q);
    *out = q;
    return AGES_OK;
}

} // namespace manylight
} // namespace ages
