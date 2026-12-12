// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. World radiance cache lookups over the clipmaps, indirection
// buffer and probe table the native library writes each frame.
#ifndef AGES_GI_RADIANCE_CACHE_SAMPLE_HLSL
#define AGES_GI_RADIANCE_CACHE_SAMPLE_HLSL

#include "AgesGiGpu.hlsl"
#include "../EpicDerived/AgesGiSh.hlsl"
#include "../EpicDerived/AgesGiSampling.hlsl"

float4 _AgesGiRcInfo;   // x: clipmap count, y: directions per probe side
float4 _AgesGiRcAtlas;  // x: probes per atlas row, zw: atlas texels

StructuredBuffer<AgesGiClipmap> _AgesGiClipmaps;
StructuredBuffer<uint> _AgesGiIndirection;
StructuredBuffer<AgesGiProbe> _AgesGiProbes;

// Top left texel of a probe's tile, which has a 1 texel border.
uint2 AgesGiRcTileOrigin(uint probe)
{
    uint perRow = (uint)_AgesGiRcAtlas.x;
    return uint2(probe % perRow, probe / perRow) * ((uint)_AgesGiRcInfo.y + 2);
}

#ifndef AGES_GI_RC_NO_READ

StructuredBuffer<float4> _AgesGiRcShRead;     // 7 per probe, [6].w: 0 for a probe inside geometry
Texture2D<float4> _AgesGiRcRadianceRead;

// Finest clipmap that holds the eight cells around p.
bool AgesGiRcLevel(float3 p, out uint level, out AgesGiClipmap clipmap, out int3 base, out float3 f)
{
    base = 0;
    f = 0;
    clipmap = (AgesGiClipmap)0;
    [loop] for (level = 0; level < (uint)_AgesGiRcInfo.x; level++)
    {
        clipmap = _AgesGiClipmaps[level];
        float3 g = (p - clipmap.origin) / clipmap.cellSize - 0.5;
        base = (int3)floor(g);
        f = g - floor(g);
        if (all(base >= 0) && all(base < (int)clipmap.resolution - 1)) return true;
    }
    return false;
}

// The probe of one of the eight cells and its interpolation weight (0 if unusable).
float AgesGiRcCorner(uint level, AgesGiClipmap clipmap, int3 base, float3 f, uint i, out uint probe)
{
    int3 o = int3(i & 1, (i >> 1) & 1, i >> 2);
    probe = _AgesGiIndirection[AgesGiIndirectionIndex(clipmap, level, base + o)];
    if (probe == AGES_GI_INVALID_INDEX) return 0;    // checked alone: || need not short-circuit
    if (!(_AgesGiProbes[probe].flags & AGES_GI_PROBE_TRACED)) return 0;
    float3 w = lerp(1 - f, f, (float3)o);
    return w.x * w.y * w.z * _AgesGiRcShRead[probe * AGES_GI_SH_FLOAT4S + 6].w;
}

// Radiance arriving at p from direction dir, for the far end of short rays.
bool AgesGiRcRadiance(float3 p, float3 dir, out float3 radiance)
{
    radiance = 0;
    uint level; AgesGiClipmap clipmap; int3 base; float3 f;
    if (!AgesGiRcLevel(p, level, clipmap, base, f)) return false;
    float2 square = AgesGiSphereToSquare(dir) * _AgesGiRcInfo.y;
    float total = 0;
    for (uint i = 0; i < 8; i++)
    {
        uint probe;
        float w = AgesGiRcCorner(level, clipmap, base, f, i, probe);
        if (w <= 0) continue;
        float2 uv = (AgesGiRcTileOrigin(probe) + 1 + square) / _AgesGiRcAtlas.zw;
        radiance += _AgesGiRcRadianceRead.SampleLevel(AgesGi_linear_clamp_sampler, uv, 0).rgb * w;
        total += w;
    }
    if (total <= 0) return false;
    radiance /= total;
    return true;
}

bool AgesGiRcIrradiance(float3 p, float3 n, out float3 irradiance)
{
    irradiance = 0;
    uint level; AgesGiClipmap clipmap; int3 base; float3 f;
    if (!AgesGiRcLevel(p, level, clipmap, base, f)) return false;
    float total = 0;
    for (uint i = 0; i < 8; i++)
    {
        uint probe;
        float w = AgesGiRcCorner(level, clipmap, base, f, i, probe);
        if (w <= 0) continue;
        float3 to = _AgesGiProbes[probe].position - p;
        float facing = dot(to, n) / max(length(to), 1e-5) * 0.5 + 0.5;
        w *= facing * facing + 0.05;
        float4 packed[AGES_GI_SH_FLOAT4S];
        for (uint k = 0; k < AGES_GI_SH_FLOAT4S; k++) packed[k] = _AgesGiRcShRead[probe * AGES_GI_SH_FLOAT4S + k];
        irradiance += AgesGiShIrradiance(AgesGiShUnpack(packed), n) * w;
        total += w;
    }
    if (total <= 0) return false;
    irradiance /= total;
    return true;
}

#endif // AGES_GI_RC_NO_READ

#endif // AGES_GI_RADIANCE_CACHE_SAMPLE_HLSL
