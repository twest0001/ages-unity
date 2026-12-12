// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. Diffuse irradiance per pixel from the four surrounding screen
// probes (weights: EpicDerived/ScreenProbeInterpolation.hlsl), radiance cache
// as our fallback. The rest of the 5.9 integrate pass is still to port.
#ifndef AGES_GI_FINAL_GATHER_HLSL
#define AGES_GI_FINAL_GATHER_HLSL

#include "AgesGiGpu.hlsl"
#include "../EpicDerived/AgesGiSh.hlsl"
#include "AgesGiRadianceCacheSample.hlsl"

Texture2D<float> _AgesGiSceneDepth;
Texture2D<float4> _AgesGiSceneNormals;
Texture2D<float4> _AgesGiProbePosition;
StructuredBuffer<float4> _AgesGiProbeShRead;
RWTexture2D<float4> _AgesGiIrradianceOut;   // a: linear depth, 0 sky

#include "../EpicDerived/ScreenProbeInterpolation.hlsl"

[numthreads(8, 8, 1)]
void AgesGiIntegrate(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= (uint2)_AgesGiScreenSize.xy)) return;
    float depth = _AgesGiSceneDepth.Load(int3(id.xy, 0));
    if (AgesGiIsSky(depth))
    {
        _AgesGiIrradianceOut[id.xy] = 0;
        return;
    }
    float3 p = AgesGiWorldFromDepth((id.xy + 0.5) * _AgesGiScreenSize.zw, depth);
    float3 n = normalize(_AgesGiSceneNormals.Load(int3(id.xy, 0)).xyz);
    float linearDepth = AgesGiLinearDepth(depth);

    int2 first;
    float4 weights;
    float2 offset = AgesGiProbeLookupJitter(id.xy, p, n, linearDepth);
    AgesGiScreenProbeWeights(id.xy + 0.5, offset, p, n, linearDepth, first, weights);
    float3 irradiance = 0;
    for (int i = 0; i < 4; i++)
    {
        if (weights[i] <= 0) continue;
        int2 at = min(first + int2(i & 1, i >> 1), (int2)_AgesGiProbeCount.xy - 1);
        uint base = (uint)(at.y * (int)_AgesGiProbeCount.x + at.x) * AGES_GI_SH_FLOAT4S;
        float4 packed[AGES_GI_SH_FLOAT4S];
        for (uint k = 0; k < AGES_GI_SH_FLOAT4S; k++) packed[k] = _AgesGiProbeShRead[base + k];
        irradiance += AgesGiShIrradiance(AgesGiShUnpack(packed), n) * weights[i];
    }

    // Nested: && need not short-circuit here, and the call clears its output.
    if (dot(weights, 1) <= 0)
    {
        if (!AgesGiRcIrradiance(p + n * (linearDepth * 0.01), n, irradiance))
            irradiance = AgesGiSky(n) * AGES_GI_PI;
    }

    _AgesGiIrradianceOut[id.xy] = float4(irradiance, linearDepth);
}

#endif // AGES_GI_FINAL_GATHER_HLSL
