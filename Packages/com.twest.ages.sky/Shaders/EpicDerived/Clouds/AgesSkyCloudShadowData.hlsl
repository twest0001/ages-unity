// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VolumetricCloudCommon.ush (GetCloudVolumetricShadow)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: camera-relative positions; shadow map UVs are ndc * 0.5 + 0.5 (the
// trace kernels write them the same way).

#ifndef AGES_SKY_CLOUD_SHADOW_DATA_HLSL
#define AGES_SKY_CLOUD_SHADOW_DATA_HLSL

#include "../../../ShaderLibrary/ages_sky_bindings.hlsl"

// Optical depth between a position and the light of a cloud shadow map. A texel
// holds r front depth km, g mean extinction 1/m, b max optical depth.
float AgesSkyCloudShadowOpticalDepth(float3 positionCR, float4x4 crToLightClip, float farDepthKm,
                                     Texture2D<float4> shadowMap)
{
    float4 clip = mul(crToLightClip, float4(positionCR, 1.0));
    clip.xyz /= clip.w;
    float2 uv = clip.xy * 0.5 + 0.5;

    float3 data = AGES_SKY_SAMPLE_LEVEL(shadowMap, AgesSkyLinearClampSampler, uv, 0.0).rgb;
    float sampleDepthKm = saturate(1.0 - clip.z) * farDepthKm; // AGES-AXIS-OK: clip depth
    float opticalDepth = data.g * (max(0.0, sampleDepthKm - data.r) * 1000.0);
    return min(data.b, opticalDepth);
}

#endif
