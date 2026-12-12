// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualTextureCommon.ush (MipLevelAniso2D, TextureComputeVirtualMipLevel)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changed: one page table per texture, UV from a box in the host's space, no adaptive
// tables, UV outside the box is rejected instead of clamped.
#ifndef AGES_VT_COMMON_HLSL
#define AGES_VT_COMMON_HLSL

#include "../../ShaderLibrary/ages_vt_bindings.hlsl"

// Where a pixel falls in a virtual texture.
struct AgesVtLookup
{
    bool inside;       // in the box
    float2 pages;      // position in level-0 pages
    float2 ddxPages;
    float2 ddyPages;
    int level;         // unclamped; negative when the texture is magnified
};

float AgesVtMipLevelAniso2D(float2 dUVdx, float2 dUVdy, float maxAnisoLog2)
{
    const float px = max(dot(dUVdx, dUVdx), 1e-20f);
    const float py = max(dot(dUVdy, dUVdy), 1e-20f);
    const float minLevel = 0.5f * log2(min(px, py));
    const float maxLevel = 0.5f * log2(max(px, py));
    const float anisoBias = min(maxLevel - minLevel, maxAnisoLog2);
    return maxLevel - anisoBias;
}

// positionCR is relative to the render origin; noise in [0,1) makes the choice of
// level stochastic, which filters between levels over neighbouring pixels.
AgesVtLookup AgesVtComputeLookup(AgesVtGpuTexture t, float3 positionCR, float3 ddxP, float3 ddyP, float mipBias,
                                 float noise)
{
    AgesVtLookup o;
    const float3 p = positionCR - t.origin_cr.xyz;
    const float2 uv = float2(dot(p, t.axis_u_over_size.xyz), dot(p, t.axis_v_over_size.xyz));
    const float2 size = float2(t.table.xy);
    // A table of zero pages is an unused constant block.
    o.inside = t.table.x != 0u && all(uv >= 0.0f) && all(uv < 1.0f);
    o.pages = uv * size;
    o.ddxPages = float2(dot(ddxP, t.axis_u_over_size.xyz), dot(ddxP, t.axis_v_over_size.xyz)) * size;
    o.ddyPages = float2(dot(ddyP, t.axis_u_over_size.xyz), dot(ddyP, t.axis_v_over_size.xyz)) * size;
    // Pages per pixel, then texels: add log2 of the page size.
    const float level = AgesVtMipLevelAniso2D(o.ddxPages, o.ddyPages, t.atlas.w) + t.bias.y + t.bias.x + mipBias + noise;
    o.level = (int)floor(clamp(level, -16.0f, 32.0f));
    return o;
}

#endif
