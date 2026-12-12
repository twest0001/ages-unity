// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code (a 5.9 port of the tracing is still to do), tracing with the
// derived screen trace. Screen space radiance probes:
//   AgesGiPlaceScreenProbes   one probe per 16x16 tile, jittered per frame
//   AgesGiTraceScreenProbes   8x8 sphere directions: screen, then distance field,
//                             then the radiance cache beyond the short range
//   (AgesGiFilterScreenProbes is in EpicDerived/ScreenProbeFilter.hlsl)
//   AgesGiProjectScreenProbes radiance to SH
// Radiance alpha is the hit distance, -1 for directions below the surface.
#ifndef AGES_GI_SCREEN_PROBE_GATHER_HLSL
#define AGES_GI_SCREEN_PROBE_GATHER_HLSL

#include "AgesGiGpu.hlsl"
#include "../EpicDerived/AgesGiSh.hlsl"
#include "../EpicDerived/AgesGiSampling.hlsl"
#include "../EpicDerived/ScreenTrace.hlsl"
#include "AgesGiWorldTrace.hlsl"
#include "AgesGiRadianceCacheSample.hlsl"

Texture2D<float4> _AgesGiSceneNormals;   // world space
Texture2D<float4> _AgesGiHistoryColor;   // last frame's scene color
Texture2D<float4> _AgesGiProbePosition;  // xyz world, w linear depth (0 invalid)
Texture2D<float4> _AgesGiProbeNormal;
Texture2D<float4> _AgesGiProbeRadiance;
RWTexture2D<float4> _AgesGiProbePositionOut;
RWTexture2D<float4> _AgesGiProbeNormalOut;
RWTexture2D<float4> _AgesGiProbeRadianceOut;
RWStructuredBuffer<float4> _AgesGiProbeSh;   // 7 per probe
float4 _AgesGiScreenTraceParams;             // x: distance, y: iterations, z: thickness

#include "../EpicDerived/ScreenProbeInterpolation.hlsl"

[numthreads(8, 8, 1)]
void AgesGiPlaceScreenProbes(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= (uint2)_AgesGiProbeCount.xy)) return;
    uint2 pixel = min(id.xy * AGES_GI_PROBE_SPACING + AgesGiScreenTileJitter(), (uint2)_AgesGiScreenSize.xy - 1);
    float depth = _AgesGiSceneDepth.Load(int3(pixel, 0));
    if (AgesGiIsSky(depth))
    {
        _AgesGiProbePositionOut[id.xy] = 0;
        _AgesGiProbeNormalOut[id.xy] = 0;
        return;
    }
    float3 p = AgesGiWorldFromDepth((pixel + 0.5) * _AgesGiScreenSize.zw, depth);
    _AgesGiProbePositionOut[id.xy] = float4(p, AgesGiLinearDepth(depth));
    _AgesGiProbeNormalOut[id.xy] = float4(normalize(_AgesGiSceneNormals.Load(int3(pixel, 0)).xyz), 0);
}

float3 AgesGiProbeDirection(uint2 texel)
{
    float2 jitter = AgesGiRandom2(uint3(texel, AgesGiFrame()));
    return AgesGiSquareToSphere((texel + jitter) / AGES_GI_PROBE_RES);
}

float4 AgesGiTraceProbeRay(float3 p, float3 n, float depth, float3 dir)
{
    float bias = max(depth * 0.002, AgesGiMetres(0.01));
    float3 origin = p + n * bias;

    float2 hitUv;
    if (AgesGiTraceScreen(origin, dir, _AgesGiScreenTraceParams.x, (uint)_AgesGiScreenTraceParams.y, _AgesGiScreenTraceParams.z, hitUv))
    {
        float hitDepth = _AgesGiSceneDepth.SampleLevel(AgesGi_point_clamp_sampler, hitUv, 0);
        float3 hit = AgesGiWorldFromDepth(hitUv, hitDepth);
        float4 prev = AgesGiProject(_AgesGiPrevViewProj, hit);
        if (prev.w > 0 && all(prev.xy >= 0) && all(prev.xy <= 1))
            return float4(_AgesGiHistoryColor.SampleLevel(AgesGi_linear_clamp_sampler, prev.xy, 0).rgb, distance(hit, p));
    }

    float maxDistance = _AgesGiProbeCount.w;
    float hitT;
    // Step out by a voxel so the ray does not stop on its own surface.
    float d, voxel; int level;
    float skip = AgesGiDistance(origin, d, voxel, level) ? voxel : 0;
    float3 start = origin + n * skip;
    if (AgesGiTraceDistanceField(start, dir, maxDistance, 64, hitT))
        return float4(AgesGiHitRadiance(start, dir, hitT), hitT);

    float3 beyond;
    if (AgesGiRcRadiance(start + dir * maxDistance, dir, beyond)) return float4(beyond, maxDistance);
    return float4(AgesGiSky(dir), maxDistance);
}

[numthreads(AGES_GI_PROBE_RES, AGES_GI_PROBE_RES, 1)]
void AgesGiTraceScreenProbes(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID)
{
    uint2 at = group.xy * AGES_GI_PROBE_RES + local.xy;
    float4 probe = _AgesGiProbePosition.Load(int3(group.xy, 0));
    float3 n = _AgesGiProbeNormal.Load(int3(group.xy, 0)).xyz;
    float3 dir = AgesGiProbeDirection(local.xy);
    if (probe.w <= 0 || dot(dir, n) <= 0)
    {
        _AgesGiProbeRadianceOut[at] = float4(0, 0, 0, -1);
        return;
    }
    _AgesGiProbeRadianceOut[at] = AgesGiTraceProbeRay(probe.xyz, n, probe.w, dir);
}

[numthreads(8, 8, 1)]
void AgesGiProjectScreenProbes(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= (uint2)_AgesGiProbeCount.xy)) return;
    AgesGiShRgb sh = (AgesGiShRgb)0;
    const float solidAngle = 4 * AGES_GI_PI / (AGES_GI_PROBE_RES * AGES_GI_PROBE_RES);
    for (uint y = 0; y < AGES_GI_PROBE_RES; y++)
        for (uint x = 0; x < AGES_GI_PROBE_RES; x++)
        {
            float4 r = _AgesGiProbeRadiance.Load(int3(id.xy * AGES_GI_PROBE_RES + uint2(x, y), 0));
            if (r.a < 0) continue;
            AgesGiShAccumulateRgb(sh, AgesGiProbeDirection(uint2(x, y)), r.rgb, solidAngle);
        }
    float4 packed[AGES_GI_SH_FLOAT4S];
    AgesGiShPack(sh, packed);
    uint base = (id.y * (uint)_AgesGiProbeCount.x + id.x) * AGES_GI_SH_FLOAT4S;
    for (uint k = 0; k < AGES_GI_SH_FLOAT4S; k++) _AgesGiProbeSh[base + k] = packed[k];
}

#include "../EpicDerived/ScreenProbeFilter.hlsl"

#endif // AGES_GI_SCREEN_PROBE_GATHER_HLSL
