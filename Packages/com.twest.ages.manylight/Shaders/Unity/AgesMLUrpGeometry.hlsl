// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code: the geometry hooks of the classification, trace and denoise
// kernels, read from URP's depth, GBuffer and motion vector textures.
#ifndef AGES_MANYLIGHT_URP_GEOMETRY_HLSL
#define AGES_MANYLIGHT_URP_GEOMETRY_HLSL

#include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
#include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/GBufferCommon.hlsl"
#include "../../ShaderLibrary/ages_manylight_constants.hlsl"
#include "../../ShaderLibrary/ages_manylight_random.hlsl"

Texture2D<float> _CameraDepthTexture;
Texture2D<float4> _GBuffer0;               // a: material flags
Texture2D<float4> _GBuffer2;               // rgb: normal, a: smoothness
Texture2D<float4> _AgesMLMotionTexture;    // uv now minus uv last frame

float AgesMLDeviceDepth(uint2 pixel) { return _CameraDepthTexture[pixel]; }

bool AgesMLIsSurface(uint2 pixel)
{
    float z = _CameraDepthTexture[pixel];
    bool reversed = (AgesML_Counts.z & AGES_ML_CLIP_REVERSED_Z) != 0u;
    return reversed ? z > 0.0 : z < 1.0;
}

float3 AgesMLSurfaceNormal(uint2 pixel)
{
    return normalize(UnpackGBufferNormal(_GBuffer2[pixel].rgb));
}

float AgesMLSurfaceRoughness(uint2 pixel) { return 1.0 - _GBuffer2[pixel].a; }

float3 AgesMLRelPositionAt(float2 pixelCentre, float deviceZ)
{
    float2 ndc = pixelCentre * AgesML_ViewSize.zw * 2.0 - 1.0;
    if (AgesML_Counts.z & AGES_ML_CLIP_UV_Y_DOWN)
        ndc.y = -ndc.y;
    float z = (AgesML_Counts.z & AGES_ML_CLIP_DEPTH_ZERO_TO_ONE) ? deviceZ : deviceZ * 2.0 - 1.0;
    float4 p = mul(AgesML_ClipToWorldCr, float4(ndc, z, 1.0));
    return p.xyz / p.w;
}

// View depth does not depend on the screen position for a perspective camera.
float AgesMLLinearDepth(float deviceZ)
{
    return dot(AgesMLRelPositionAt(AgesML_ViewSize.xy * 0.5, deviceZ), AgesML_CameraForwardNear.xyz);
}

float3 AgesMLRelPosition(uint2 pixel, out float linearDepth)
{
    float3 p = AgesMLRelPositionAt(float2(pixel) + 0.5, AgesMLDeviceDepth(pixel));
    linearDepth = dot(p, AgesML_CameraForwardNear.xyz);
    return p;
}

float4 AgesMLRelToClip(float3 relPosition) { return mul(AgesML_WorldCrToClip, float4(relPosition, 1.0)); }

float2 AgesMLClipToPixel(float4 clip)
{
    float2 ndc = clip.xy / clip.w;
    if (AgesML_Counts.z & AGES_ML_CLIP_UV_Y_DOWN)
        ndc.y = -ndc.y;
    return (ndc * 0.5 + 0.5) * AgesML_ViewSize.xy;
}

float2 AgesMLMotion(uint2 pixel) { return _AgesMLMotionTexture[pixel].xy; }

// Camera motion only: a moving object's own depth change is not known.
float AgesMLPrevLinearDepth(float3 relPosition)
{
    return mul(AgesML_PrevWorldCrToClip, float4(relPosition, 1.0)).w;
}

float AgesMLNoise(uint2 pixel, uint frame) { return AgesMLNoiseScalar(pixel, frame); }

uint2 AgesMLRandomSeed(uint2 cell, uint frame)
{
    uint a = AgesMLPcg(cell.x + AgesMLPcg(cell.y + AgesMLPcg(frame)));
    return uint2(a & 0xFFFFu, a >> 16);
}

#endif
