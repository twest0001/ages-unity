// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code: box projection shared by the caster rasterisers. Include after
// the contract header (Contract/AgesVsmGpu.hlsl).
#ifndef AGES_VSM_CASTER_MATH_HLSL
#define AGES_VSM_CASTER_MATH_HLSL

float3 AgesVsmCasterTranslate(AgesVsmRasterView v, float3 world)
{
    return (world + v.preViewTranslationHigh) + v.preViewTranslationLow;
}

// World-space half extent of a local box under a row-major 3x4 affine.
float3 AgesVsmCasterWorldExtent(float4 row0, float4 row1, float4 row2, float3 localExtent)
{
    return float3(dot(abs(row0.xyz), localExtent), dot(abs(row1.xyz), localExtent), dot(abs(row2.xyz), localExtent));
}

// Virtual-texel bounds of a world-space box in a view of `resolution` texels
// across. False when the box is behind the far plane (or, for views that clip
// it, in front of the near plane) or behind the eye. A box straddling the eye
// plane covers the whole map.
bool AgesVsmCasterBoxTexelsDepth(AgesVsmRasterView v, float resolution, float3 worldCenter, float3 worldExtent,
                                 out float2 lo, out float2 hi, out float nearestDepth)
{
    lo = float2(0.0, 0.0);
    hi = float2(resolution, resolution);
    nearestDepth = 1.0;                 // reversed Z: unknown means in front of everything
    const float3 center = AgesVsmCasterTranslate(v, worldCenter);
    float2 ndcLo, ndcHi, z;
    if ((v.flags & AGES_VSM_VIEW_FLAG_ORTHO) != 0u)
    {
        const float4 p = float4(center, 1.0);
        const float3 mid = float3(dot(v.translatedWorldToClip[0], p), dot(v.translatedWorldToClip[1], p),
                                  dot(v.translatedWorldToClip[2], p));
        const float3 ext = float3(dot(abs(v.translatedWorldToClip[0].xyz), worldExtent),
                                  dot(abs(v.translatedWorldToClip[1].xyz), worldExtent),
                                  dot(abs(v.translatedWorldToClip[2].xyz), worldExtent));
        ndcLo = mid.xy - ext.xy;
        ndcHi = mid.xy + ext.xy;
        z = float2(mid.z - ext.z, mid.z + ext.z);
    }
    else
    {
        ndcLo = float2(1e30, 1e30);
        ndcHi = float2(-1e30, -1e30);
        z = float2(1e30, -1e30);
        uint behind = 0u;
        for (uint i = 0u; i < 8u; i++)
        {
            const float3 corner = center + worldExtent * float3((i & 1u) ? 1.0 : -1.0, (i & 2u) ? 1.0 : -1.0, (i & 4u) ? 1.0 : -1.0);
            const float4 clip = AgesVsmTranslatedToClip(v, corner);
            if (clip.w <= 1e-6)
            {
                behind++;
                continue;
            }
            const float3 ndc = clip.xyz / clip.w;
            ndcLo = min(ndcLo, ndc.xy);
            ndcHi = max(ndcHi, ndc.xy);
            z = float2(min(z.x, ndc.z), max(z.y, ndc.z));
        }
        if (behind == 8u)
            return false;
        if (behind != 0u)
            return true;
    }
    if (z.y <= 0.0 || ((v.flags & AGES_VSM_VIEW_FLAG_NEAR_CLIP) != 0u && z.x > 1.0))
        return false;
    lo = float2(ndcLo.x * 0.5 + 0.5, 0.5 - 0.5 * ndcHi.y) * resolution;
    hi = float2(ndcHi.x * 0.5 + 0.5, 0.5 - 0.5 * ndcLo.y) * resolution;
    nearestDepth = z.y;
    return true;
}

bool AgesVsmCasterBoxTexels(AgesVsmRasterView v, float resolution, float3 worldCenter, float3 worldExtent,
                            out float2 lo, out float2 hi)
{
    float nearestDepth;
    return AgesVsmCasterBoxTexelsDepth(v, resolution, worldCenter, worldExtent, lo, hi, nearestDepth);
}

// Smallest mip of a page table at which an inclusive page rect spans at most
// 2 x 2 entries.
uint AgesVsmCasterRectMip(uint4 rectPages)
{
    uint level = 0u;
    while (any(((rectPages.zw >> level) - (rectPages.xy >> level)) > 1u))
        level++;
    return level;
}

#endif // AGES_VSM_CASTER_MATH_HLSL
