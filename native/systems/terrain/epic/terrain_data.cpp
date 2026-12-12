// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Landscape/Public/LandscapeDataAccess.h; Private/LandscapeEdit.cpp (GenerateHeightmapMips, UpdateDominantLayerBuffer, vertex normals); Private/LandscapeEditInterface.cpp (face normals)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_terrain_epic.h"

namespace {

constexpr float kMaxValue = 65535.0f;
constexpr float kMidValue = float(AGES_TERRAIN_HEIGHT_MID);

uint8_t pack_normal_axis(float v)
{
    const float b = v * 127.5f + 127.5f;
    return uint8_t(b < 0.0f ? 0.0f : (b > 255.0f ? 255.0f : b));
}

void normalise(float v[3])
{
    const float len = ages::dmath::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (len > 0.0f) {
        v[0] /= len;
        v[1] /= len;
        v[2] /= len;
    }
}

// One level of the mip chain. Mip vertex v sits at v * prev_quads / mip_quads in
// the previous level, so the first and last vertices of a subsection never move.
template <class T>
void mip_square(const T* src, uint32_t src_verts, uint32_t src_stride, T* dst, uint32_t dst_stride)
{
    const uint32_t dst_verts = src_verts / 2u;
    if (dst_verts < 2u) return;
    const float prev_quads = float(src_verts - 1u);
    const float inv_quads = 1.0f / float(dst_verts - 1u);
    for (uint32_t y = 0; y < dst_verts; ++y) {
        const float py = prev_quads * float(y) * inv_quads;
        uint32_t y0 = uint32_t(py);
        if (y0 > src_verts - 1u) y0 = src_verts - 1u;
        const uint32_t y1 = y0 + 1u < src_verts ? y0 + 1u : y0;
        const float fy = py - float(y0);
        for (uint32_t x = 0; x < dst_verts; ++x) {
            const float px = prev_quads * float(x) * inv_quads;
            uint32_t x0 = uint32_t(px);
            if (x0 > src_verts - 1u) x0 = src_verts - 1u;
            const uint32_t x1 = x0 + 1u < src_verts ? x0 + 1u : x0;
            const float fx = px - float(x0);
            const float v00 = float(src[y0 * src_stride + x0]), v10 = float(src[y0 * src_stride + x1]);
            const float v01 = float(src[y1 * src_stride + x0]), v11 = float(src[y1 * src_stride + x1]);
            const float a = v00 + (v10 - v00) * fx;
            const float b = v01 + (v11 - v01) * fx;
            dst[y * dst_stride + x] = T(uint32_t(a + (b - a) * fy + 0.5f));
        }
    }
}

} // namespace

float ages_terrain_epic_local_height(uint16_t value, float height_step)
{
    return (float(value) - kMidValue) * height_step;
}

uint16_t ages_terrain_epic_tex_height(float height, float height_step)
{
    float v = height / height_step + kMidValue;
    if (!(v > 0.0f)) v = 0.0f; // also NaN
    if (v > kMaxValue) v = kMaxValue;
    return uint16_t(uint32_t(v + 0.5f));
}

void ages_terrain_epic_pack_texel(uint16_t height, float normal_right, float normal_forward, uint8_t out_rgba[4])
{
    out_rgba[0] = uint8_t(height >> 8);
    out_rgba[1] = uint8_t(height & 255u);
    out_rgba[2] = pack_normal_axis(normal_right);
    out_rgba[3] = pack_normal_axis(normal_forward);
}

void ages_terrain_epic_quad_normals(float h00, float h10, float h01, float h11,
                                    float spacing_right, float spacing_forward,
                                    float out_a[3], float out_b[3])
{
    // (V00 - V10) x (V10 - V11)
    out_a[0] = spacing_forward * (h00 - h10);
    out_a[1] = spacing_right * (h10 - h11);
    out_a[2] = spacing_right * spacing_forward;
    // (V11 - V01) x (V01 - V00)
    out_b[0] = -spacing_forward * (h11 - h01);
    out_b[1] = -spacing_right * (h01 - h00);
    out_b[2] = spacing_right * spacing_forward;
    normalise(out_a);
    normalise(out_b);
}

void ages_terrain_epic_mip_u16(const uint16_t* src, uint32_t src_verts, uint32_t src_stride, uint16_t* dst, uint32_t dst_stride)
{
    mip_square(src, src_verts, src_stride, dst, dst_stride);
}

void ages_terrain_epic_mip_u8(const uint8_t* src, uint32_t src_verts, uint32_t src_stride, uint8_t* dst, uint32_t dst_stride)
{
    mip_square(src, src_verts, src_stride, dst, dst_stride);
}

uint8_t ages_terrain_epic_dominant_layer(const uint8_t* weights, uint32_t layer_count, uint8_t visibility)
{
    if (visibility > AGES_TERRAIN_HOLE_THRESHOLD) return AGES_TERRAIN_HOLE_MATERIAL;
    uint8_t dominant = AGES_TERRAIN_UNPAINTED_MATERIAL;
    uint32_t best = 0;
    for (uint32_t i = 0; i < layer_count; ++i) {
        if (weights[i] > best) {
            best = weights[i];
            dominant = uint8_t(i);
        }
    }
    return dominant;
}
