// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code (a 5.9 port of this pass is still to do). Irradiance denoising:
//   (AgesGiTemporal is in EpicDerived/TemporalAccumulation.hlsl)
//   AgesGiSpatial   one edge aware 5x5 a-trous step
// Colour textures keep linear depth in alpha.
#ifndef AGES_GI_DENOISE_HLSL
#define AGES_GI_DENOISE_HLSL

#include "AgesGiGpu.hlsl"

Texture2D<float> _AgesGiSceneDepth;
Texture2D<float4> _AgesGiSceneNormals;
Texture2D<float4> _AgesGiDenoiseInput;
Texture2D<float4> _AgesGiHistory;
Texture2D<float> _AgesGiHistoryLength;
RWTexture2D<float4> _AgesGiDenoiseOutput;
RWTexture2D<float> _AgesGiHistoryLengthOut;
float4 _AgesGiDenoiseParams; // x: max history, y: step in pixels, z: history valid

[numthreads(8, 8, 1)]
void AgesGiSpatial(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= (uint2)_AgesGiScreenSize.xy)) return;
    float4 center = _AgesGiDenoiseInput.Load(int3(id.xy, 0));
    if (center.a <= 0)
    {
        _AgesGiDenoiseOutput[id.xy] = center;
        return;
    }
    float3 n = _AgesGiSceneNormals.Load(int3(id.xy, 0)).xyz;
    static const float weights[3] = { 0.375, 0.25, 0.0625 };
    float3 sum = 0;
    float total = 0;
    for (int y = -2; y <= 2; y++)
        for (int x = -2; x <= 2; x++)
        {
            int2 at = int2(id.xy) + int2(x, y) * (int)_AgesGiDenoiseParams.y;
            if (any(at < 0) || any(at >= (int2)_AgesGiScreenSize.xy)) continue;
            float4 s = _AgesGiDenoiseInput.Load(int3(at, 0));
            if (s.a <= 0) continue;
            float w = weights[abs(x)] * weights[abs(y)];
            w *= exp(-abs(s.a - center.a) / (center.a * 0.02 + AgesGiMetres(0.01)));
            w *= pow(saturate(dot(n, _AgesGiSceneNormals.Load(int3(at, 0)).xyz)), 32);
            sum += s.rgb * w;
            total += w;
        }
    _AgesGiDenoiseOutput[id.xy] = total > 0 ? float4(sum / total, center.a) : center;
}

#include "../EpicDerived/TemporalAccumulation.hlsl"

#endif // AGES_GI_DENOISE_HLSL
