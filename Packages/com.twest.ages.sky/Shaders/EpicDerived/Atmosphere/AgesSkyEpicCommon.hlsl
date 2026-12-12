// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/Common.ush
//           Engine/Shaders/Private/ReflectionEnvironmentShared.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The few shared functions the sky shaders use.

#ifndef AGES_SKY_EPIC_COMMON_HLSL
#define AGES_SKY_EPIC_COMMON_HLSL

#include "../../../ShaderLibrary/ages_sky_common.hlsl"
#include "../../../ShaderLibrary/ages_sky_random.hlsl"
#include "../../../ShaderLibrary/ages_sky_fastmath.hlsl"

#define AGES_SKY_MAX_10BITS_FLOAT 64512.0

// Distances along a ray to a sphere (xyz centre, w radius), nearest first;
// -1 for both when the ray's line misses it.
float2 AgesSkyRayIntersectSphere(float3 rayOrigin, float3 rayDirection, float4 sphere)
{
    float3 localPosition = rayOrigin - sphere.xyz;
    float localPositionSqr = dot(localPosition, localPosition);

    float a = dot(rayDirection, rayDirection);
    float b = 2.0 * dot(rayDirection, localPosition);
    float c = localPositionSqr - sphere.w * sphere.w;

    float discriminant = b * b - 4.0 * a * c;

    float2 intersections = -1.0;
    [flatten]
    if (discriminant >= 0.0)
    {
        float sqrtDiscriminant = sqrt(discriminant);
        intersections = (-b + float2(-1.0, 1.0) * sqrtDiscriminant) / max(2.0 * a, 1.0e-30);
    }
    return intersections;
}

// Froxel slice distribution: slice = log2(depth * B + O) * S, gridZParams = (B, O, S).
float AgesSkyZSliceFromDepth(float3 gridZParams, float viewDepth)
{
    return log2(viewDepth * gridZParams.x + gridZParams.y) * gridZParams.z; // AGES-AXIS-OK: packed froxel parameters
}

float AgesSkyDepthFromZSlice(float3 gridZParams, float zSlice)
{
    return (exp2(zSlice / gridZParams.z) - gridZParams.y) / gridZParams.x; // AGES-AXIS-OK: packed froxel parameters
}

#define AGES_SKY_REFLECTION_CAPTURE_ROUGHEST_MIP 1.0
#define AGES_SKY_REFLECTION_CAPTURE_ROUGHNESS_MIP_SCALE 1.2

// Cubemap mip for a roughness, counted from the 1x1 level.
float AgesSkyCubemapMipFromRoughness(float roughness, float cubemapMaxMip)
{
    float levelFrom1x1 = AGES_SKY_REFLECTION_CAPTURE_ROUGHEST_MIP -
                         AGES_SKY_REFLECTION_CAPTURE_ROUGHNESS_MIP_SCALE * log2(max(roughness, 0.001));
    return cubemapMaxMip - 1.0 - levelFrom1x1;
}

#endif
