// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VolumetricCloudCommon.ush (GetCloudVolumetricShadow)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The two cloud hooks the sky kernels call. Include this file BEFORE any sky
// kernel file (it must come before ages_sky_bindings.hlsl declares its default
// hooks), and set AGES_SKY_SAMPLE_CLOUD_SHADOW / _SKY_AO there as needed.
//
// Strengths are already applied inside the maps.

#ifndef AGES_SKY_CLOUD_SHADOW_SAMPLE_HLSL
#define AGES_SKY_CLOUD_SHADOW_SAMPLE_HLSL

#ifndef AGES_SKY_CUSTOM_CLOUD_SHADOW
#define AGES_SKY_CUSTOM_CLOUD_SHADOW 1
#endif
#ifndef AGES_SKY_CUSTOM_CLOUD_SKY_AO
#define AGES_SKY_CUSTOM_CLOUD_SKY_AO 1
#endif

#include "AgesSkyCloudShadowData.hlsl"

// Transmittance of the clouds toward atmosphere light `lightIndex`.
float ages_sky_sample_cloud_shadow(float3 positionCR, uint lightIndex)
{
    uint i = min(lightIndex, 1u);
    float4 params = AgesSky.clouds.shadow_map_params[i];
    float transmittance = 1.0; // no map for this light
    float opticalDepth = 0.0;
    if (!(params.y > 0.0))
        opticalDepth = 0.0;
    else if (i == 0u)
        opticalDepth = AgesSkyCloudShadowOpticalDepth(positionCR, AgesSky.clouds.shadow_map_cr_to_light_clip[0],
                                                      params.x, AgesSkyCloudShadow0);
    else
        opticalDepth = AgesSkyCloudShadowOpticalDepth(positionCR, AgesSky.clouds.shadow_map_cr_to_light_clip[1],
                                                      params.x, AgesSkyCloudShadow1);
    if (params.y > 0.0)
        transmittance = saturate(exp(-opticalDepth));
    return transmittance;
}

// Visibility of the sky above a position through the clouds.
float ages_sky_sample_cloud_sky_ao(float3 positionCR)
{
    float visibility = 1.0;
    if (AgesSky.clouds.sky_ao.w > 0.0)
        visibility = saturate(exp(-AgesSkyCloudShadowOpticalDepth(positionCR, AgesSky.clouds.sky_ao_cr_to_clip,
                                                                  AgesSky.clouds.sky_ao.x, AgesSkyCloudSkyAo)));
    return visibility;
}

#endif
