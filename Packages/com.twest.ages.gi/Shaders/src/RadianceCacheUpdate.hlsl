// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code (a 5.9 port of this pass is still to do). Update of the probes in
// the native library's trace list. R = directions per side, T = ceil(R / 8),
// B = ceil((R + 2) / 8):
//   AgesGiRcTrace    dispatch (count, T, T), one ray per direction
//   (AgesGiRcFilter, between neighbouring probes: EpicDerived/RadianceCacheFilter.hlsl)
//   AgesGiRcResolve  dispatch (count, B, B), temporal blend and border
//   AgesGiRcProject  dispatch (count, 1, 1), radiance to SH
#ifndef AGES_GI_RADIANCE_CACHE_UPDATE_HLSL
#define AGES_GI_RADIANCE_CACHE_UPDATE_HLSL

#define AGES_GI_RC_NO_READ
#include "AgesGiRadianceCacheSample.hlsl"
#include "AgesGiWorldTrace.hlsl"

StructuredBuffer<uint> _AgesGiProbeTraces;
RWStructuredBuffer<float4> _AgesGiRcRays;    // count * R * R, filtered
// Newest unfiltered traces of every probe, laid out like the radiance atlas.
// a: hit distance, negative for a miss.
Texture2D<float4> _AgesGiRcTraceRead;
RWTexture2D<float4> _AgesGiRcTraceOut;
RWTexture2D<float4> _AgesGiRcRadiance;
RWStructuredBuffer<float4> _AgesGiRcSh;
float4 _AgesGiRcTraceParams; // x: max distance, y: blend towards new

float3 AgesGiRcRayDirection(uint2 texel)
{
    return AgesGiSquareToSphere((texel + 0.5) / _AgesGiRcInfo.y);
}

[numthreads(8, 8, 1)]
void AgesGiRcTrace(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID)
{
    uint res = (uint)_AgesGiRcInfo.y;
    uint2 texel = group.yz * 8 + local.xy;
    if (any(texel >= res)) return;
    AgesGiProbe probe = _AgesGiProbes[_AgesGiProbeTraces[group.x]];
    float3 dir = AgesGiRcRayDirection(texel);

    float hitT;
    bool hit = AgesGiTraceDistanceField(probe.position, dir, _AgesGiRcTraceParams.x, 96, hitT);
    float3 radiance = hit ? AgesGiHitRadiance(probe.position, dir, hitT) : AgesGiSky(dir);
    float stored = hit ? max(hitT, AgesGiMetres(0.001)) : -_AgesGiRcTraceParams.x;
    _AgesGiRcTraceOut[AgesGiRcTileOrigin(_AgesGiProbeTraces[group.x]) + 1 + texel] = float4(radiance, stored);
}

#include "../EpicDerived/RadianceCacheFilter.hlsl"

// Octahedral wrap of a coordinate one texel outside the map.
int2 AgesGiRcWrap(int2 p, int n)
{
    bool2 outside = bool2(p.x < 0 || p.x >= n, p.y < 0 || p.y >= n);
    int2 c = clamp(p, 0, n - 1);
    if (outside.x && outside.y) return int2(n - 1, n - 1) - c;
    if (outside.x) return int2(c.x, n - 1 - c.y);
    if (outside.y) return int2(n - 1 - c.x, c.y);
    return c;
}

[numthreads(8, 8, 1)]
void AgesGiRcResolve(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID)
{
    uint res = (uint)_AgesGiRcInfo.y;
    uint2 inTile = group.yz * 8 + local.xy;
    if (any(inTile >= res + 2)) return;
    uint index = _AgesGiProbeTraces[group.x];
    float blend = (_AgesGiProbes[index].flags & AGES_GI_PROBE_TRACED) ? _AgesGiRcTraceParams.y : 1.0;

    uint2 texel = (uint2)AgesGiRcWrap(int2(inTile) - 1, (int)res);
    float3 fresh = _AgesGiRcRays[group.x * res * res + texel.y * res + texel.x].rgb;
    uint2 at = AgesGiRcTileOrigin(index) + inTile;
    float3 old = _AgesGiRcRadiance[at].rgb;
    _AgesGiRcRadiance[at] = float4(blend >= 1 ? fresh : lerp(old, fresh, blend), 1);
}

[numthreads(1, 1, 1)]
void AgesGiRcProject(uint3 group : SV_GroupID)
{
    uint res = (uint)_AgesGiRcInfo.y;
    uint index = _AgesGiProbeTraces[group.x];
    uint2 origin = AgesGiRcTileOrigin(index) + 1;

    AgesGiShRgb sh = (AgesGiShRgb)0;
    float solidAngle = 4 * AGES_GI_PI / (res * res);
    for (uint y = 0; y < res; y++)
        for (uint x = 0; x < res; x++)
            AgesGiShAccumulateRgb(sh, AgesGiRcRayDirection(uint2(x, y)), _AgesGiRcRadiance[origin + uint2(x, y)].rgb, solidAngle);

    float d, voxel; int level;
    float valid = AgesGiDistance(_AgesGiProbes[index].position, d, voxel, level) && d < 0 ? 0.0 : 1.0;

    float4 packed[AGES_GI_SH_FLOAT4S];
    AgesGiShPack(sh, packed);
    packed[6].w = valid;
    for (uint k = 0; k < AGES_GI_SH_FLOAT4S; k++) _AgesGiRcSh[index * AGES_GI_SH_FLOAT4S + k] = packed[k];
}

#endif // AGES_GI_RADIANCE_CACHE_UPDATE_HLSL
