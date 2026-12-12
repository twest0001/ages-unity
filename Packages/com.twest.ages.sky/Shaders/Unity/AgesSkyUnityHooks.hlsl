// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// What URP gives the sky shaders: the binding header with Unity's answers to the
// engine hooks (main-light shadow cascades, the sky light and, with the keyword
// AGES_SKY_CLOUD_SAMPLE_LOCAL_LIGHTS, URP's point and spot lights from
// SkyLocalLights.cs). Include this first, then the sky kernel files.
#ifndef AGES_SKY_UNITY_HOOKS_HLSL
#define AGES_SKY_UNITY_HOOKS_HLSL

#ifdef AGES_SKY_UNITY_SHADOWS
#define _MAIN_LIGHT_SHADOWS_CASCADE 1
#include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
#include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Shadows.hlsl"
#define AGES_SKY_SAMPLE_LIGHT_SHADOW 1
#define AGES_SKY_CUSTOM_LIGHT_SHADOW
#endif
#define AGES_SKY_CUSTOM_SKY_LIGHT
#ifdef AGES_SKY_CLOUD_SAMPLE_LOCAL_LIGHTS
#define AGES_SKY_UNITY_LOCAL_LIGHTS 1
#define AGES_SKY_CUSTOM_LOCAL_LIGHTS
#endif

// Cloud shadows and sky occlusion: the maps are black (no shadow) when there are no clouds.
#ifndef AGES_SKY_SAMPLE_CLOUD_SHADOW
#define AGES_SKY_SAMPLE_CLOUD_SHADOW 1
#endif
#ifndef AGES_SKY_SAMPLE_CLOUD_SKY_AO
#define AGES_SKY_SAMPLE_CLOUD_SKY_AO 1
#endif

// Declares the two cloud hooks, so it comes before the shared bindings.
#include "../EpicDerived/Clouds/AgesSkyCloudShadowSample.hlsl"
#include "../../ShaderLibrary/ages_sky_bindings.hlsl"

// Sky light as unity_SHAr/g/b, in luminance (not pre-exposed).
float4 AgesSkyUnitySkyLightR;
float4 AgesSkyUnitySkyLightG;
float4 AgesSkyUnitySkyLightB;

AgesSkyLightSH ages_sky_sky_light_sh()
{
    AgesSkyLightSH sh;
    sh.r = AgesSkyUnitySkyLightR;
    sh.g = AgesSkyUnitySkyLightG;
    sh.b = AgesSkyUnitySkyLightB;
    return sh;
}

#ifdef AGES_SKY_UNITY_LOCAL_LIGHTS
// Point and spot lights, unshadowed, with URP's attenuation (SkyLocalLights.Record).
struct AgesSkyUnityLocalLight
{
    float4 positionRange;   // camera-relative position, 1 / range^2
    float4 color;           // lux at one host unit (before distance attenuation)
    float4 spotDirection;   // w 1 for a spot
    float4 spotAttenuation; // x scale, y offset of the cone
};
StructuredBuffer<AgesSkyUnityLocalLight> AgesSkyUnityLocalLights;
uint AgesSkyUnityLocalLightCount;

uint ages_sky_local_light_count(AgesSkyLocalLightQuery query)
{
    return AgesSkyUnityLocalLightCount;
}

AgesSkyLocalLight ages_sky_local_light(AgesSkyLocalLightQuery query, uint index)
{
    AgesSkyUnityLocalLight data = AgesSkyUnityLocalLights[index];
    float3 toLight = data.positionRange.xyz - query.positionCR;
    float distanceSqr = max(dot(toLight, toLight), max(query.distanceBiasSqr, 1.0e-8));
    float3 direction = toLight * rsqrt(distanceSqr);
    // URP's smooth range window.
    float window = saturate(1.0 - distanceSqr * data.positionRange.w);
    float attenuation = window * window / distanceSqr;
    if (data.spotDirection.w > 0.0)
    {
        float cone = saturate(dot(data.spotDirection.xyz, -direction) * data.spotAttenuation.x + data.spotAttenuation.y);
        attenuation *= cone * cone;
    }
    AgesSkyLocalLight light;
    light.directionToLight = direction;
    light.illuminance = data.color.rgb * attenuation;
    return light;
}

float ages_sky_local_light_distance(AgesSkyLocalLightQuery query, uint index)
{
    return length(AgesSkyUnityLocalLights[index].positionRange.xyz - query.positionCR);
}
#endif

#ifdef AGES_SKY_UNITY_SHADOWS
// Which atmosphere light is URP's main light (the one with the shadow map).
uint AgesSkyUnityMainLight;

float ages_sky_sample_light_shadow(float3 positionCR, uint lightIndex)
{
    float shadow = 1.0;
    if (lightIndex == AgesSkyUnityMainLight)
    {
        float3 positionWS = positionCR + AgesSky.view.camera_position.xyz;
        shadow = MainLightRealtimeShadow(TransformWorldToShadowCoord(positionWS));
    }
    return shadow;
}
#endif

#endif
