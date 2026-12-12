// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Fog and aerial perspective for transparent materials. Include it after URP's
// Core.hlsl and apply it to the lit colour:
//
//     #include "Packages/com.twest.ages.sky/Shaders/Unity/AgesSkyFog.hlsl"
//     color.rgb = AgesSkyApplyFog(color.rgb, input.positionWS);
//
// In Shader Graph, point a Custom Function node (File mode) at this file with the
// function name AgesSkyFog, inputs PositionWS (Vector3, world space) and Color
// (Vector3), and output Out (Vector3). Without an AGES sky nothing changes.
#ifndef AGES_SKY_FOG_HLSL
#define AGES_SKY_FOG_HLSL

Texture3D<float4> _AgesSkyTranslucencyFog;
SamplerState sampler_AgesSkyLinearClamp;
float4 _AgesSkyTranslucencyParams; // x 1 / first depth scale, y 1 / log2 range, z 1 while a sky is drawing

// rgb: pre-exposed light scattered toward the camera; a: transmittance.
float4 AgesSkyFogAt(float3 positionWS)
{
    float4 result = float4(0.0, 0.0, 0.0, 1.0);
#ifndef SHADERGRAPH_PREVIEW
    if (_AgesSkyTranslucencyParams.z > 0.5)
    {
        float4 clip = mul(UNITY_MATRIX_VP, float4(positionWS, 1.0));
        float2 uv = clip.xy / clip.w * 0.5 + 0.5;
#if UNITY_UV_STARTS_AT_TOP
        uv.y = 1.0 - uv.y;
#endif
        float viewDepth = max(-mul(UNITY_MATRIX_V, float4(positionWS, 1.0)).z, 0.0);
        float slice = log2(1.0 + viewDepth * _AgesSkyTranslucencyParams.x) * _AgesSkyTranslucencyParams.y;
        result = _AgesSkyTranslucencyFog.SampleLevel(sampler_AgesSkyLinearClamp, float3(uv, saturate(slice)), 0.0);
    }
#endif
    return result;
}

float3 AgesSkyApplyFog(float3 color, float3 positionWS)
{
    float4 fog = AgesSkyFogAt(positionWS);
    return color * fog.a + fog.rgb;
}

void AgesSkyFog_float(float3 PositionWS, float3 Color, out float3 Out)
{
    Out = AgesSkyApplyFog(Color, PositionWS);
}

void AgesSkyFog_half(half3 PositionWS, half3 Color, out half3 Out)
{
    Out = AgesSkyApplyFog(Color, PositionWS);
}

#endif
