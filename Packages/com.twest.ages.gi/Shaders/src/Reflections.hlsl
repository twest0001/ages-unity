// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code (a 5.9 port of this pass is still to do). One reflection ray per
// pixel: screen, then distance field and surface cache, then sky. Surfaces
// rougher than the limit take the diffuse result instead. Output alpha is linear
// depth, so AgesGiTemporal accumulates it. Needs smoothness in normals alpha.
#ifndef AGES_GI_REFLECTIONS_HLSL
#define AGES_GI_REFLECTIONS_HLSL

#include "AgesGiGpu.hlsl"
#include "../EpicDerived/AgesGiSampling.hlsl"
#include "../EpicDerived/ScreenTrace.hlsl"
#include "AgesGiWorldTrace.hlsl"

Texture2D<float4> _AgesGiSceneNormals;   // world space, a: smoothness
Texture2D<float4> _AgesGiHistoryColor;
Texture2D<float4> _AgesGiDiffuse;        // denoised irradiance
RWTexture2D<float4> _AgesGiReflectionOut;
float4 _AgesGiReflectionParams;          // x: max roughness, y: max ray distance
float4 _AgesGiScreenTraceParams;         // x: distance, y: iterations, z: thickness

float3 AgesGiReflectionRay(float3 p, float3 n, float depth, float3 dir)
{
    float3 origin = p + n * max(depth * 0.002, AgesGiMetres(0.01));
    float2 hitUv;
    if (AgesGiTraceScreen(origin, dir, _AgesGiScreenTraceParams.x, (uint)_AgesGiScreenTraceParams.y, _AgesGiScreenTraceParams.z, hitUv))
    {
        float hitDepth = _AgesGiSceneDepth.SampleLevel(AgesGi_point_clamp_sampler, hitUv, 0);
        float4 prev = AgesGiProject(_AgesGiPrevViewProj, AgesGiWorldFromDepth(hitUv, hitDepth));
        if (prev.w > 0 && all(prev.xy >= 0) && all(prev.xy <= 1))
            return _AgesGiHistoryColor.SampleLevel(AgesGi_linear_clamp_sampler, prev.xy, 0).rgb;
    }
    float d, voxel; int level;
    float3 start = origin + n * (AgesGiDistance(origin, d, voxel, level) ? voxel : 0);
    float hitT;
    if (AgesGiTraceDistanceField(start, dir, _AgesGiReflectionParams.y, 96, hitT))
        return AgesGiHitRadiance(start, dir, hitT);
    return AgesGiSky(dir);
}

[numthreads(8, 8, 1)]
void AgesGiTraceReflections(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= (uint2)_AgesGiScreenSize.xy)) return;
    float depth = _AgesGiSceneDepth.Load(int3(id.xy, 0));
    if (AgesGiIsSky(depth))
    {
        _AgesGiReflectionOut[id.xy] = 0;
        return;
    }
    float4 normal = _AgesGiSceneNormals.Load(int3(id.xy, 0));
    float3 n = normalize(normal.xyz);
    float roughness = 1 - saturate(normal.a);
    float linearDepth = AgesGiLinearDepth(depth);
    float3 rough = _AgesGiDiffuse.Load(int3(id.xy, 0)).rgb / AGES_GI_PI;

    // Fade to the diffuse result over the last fifth of the roughness range.
    float maxRoughness = _AgesGiReflectionParams.x;
    float fade = saturate((roughness - 0.8 * maxRoughness) / max(0.2 * maxRoughness, 1e-3));
    float3 radiance = rough;
    if (fade < 1)
    {
        float3 p = AgesGiWorldFromDepth((id.xy + 0.5) * _AgesGiScreenSize.zw, depth);
        float3 v = -normalize(p); // the camera is the origin
        float3x3 basis = AgesGiTangentBasis(n);
        float3 vt = mul(basis, v);
        float2 e = AgesGiRandom2(uint3(id.xy, AgesGiFrame()));
        float3 h = AgesGiSampleVisibleGGX(e, roughness * roughness, vt);
        float3 dir = mul(reflect(-vt, h), basis);
        if (dot(dir, n) <= 0) dir = reflect(-v, n);
        radiance = lerp(AgesGiReflectionRay(p, n, linearDepth, dir), rough, fade);
    }
    _AgesGiReflectionOut[id.xy] = float4(radiance, linearDepth);
}

#endif // AGES_GI_REFLECTIONS_HLSL
