// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code: how custom shaders read the virtual shadow maps. URP's own
// additional-light shadows stay available to shaders that don't use this.
//
// AgesShadowsLocal returns the shadow factor (1 = lit) of one of the spot or
// point lights the VSM projects for the camera, found by its position. It is
// also a Shader Graph node.
//
// For surfaces that are not in the camera depth (transparents), define
// AGES_SHADOWS_DIRECTIONAL_LOOKUP before including this file to get
// AgesVsmSampleDirectional(positionWS), which reads the main light's pages at a
// world position. That part compiles code derived from Unreal Engine
// (Shaders/EpicDerived) into the shader.
#ifndef AGES_SHADOWS_LOCAL_HLSL
#define AGES_SHADOWS_LOCAL_HLSL

#include "ShaderApiReflectionSupport.hlsl"

// Set by the page pipeline after the local projection.
Texture2D<float4> _AgesVsmLocalShadowMask;
SamplerState ages_point_clamp_sampler;
float4 _AgesVsmLocalLightPositions[4];     // xyz world position, w = 1 when the channel is used
int _AgesVsmLocalLightCount;

/// <funchints>
///     <sg:ProviderKey>com.twest.ages.shadows.LocalShadow</sg:ProviderKey>
///     <sg:DisplayName>AGES Local Light Shadow</sg:DisplayName>
///     <sg:ReturnDisplayName>Shadow</sg:ReturnDisplayName>
///     <sg:SearchCategory>AGES/Shadows</sg:SearchCategory>
///     <sg:SearchTerms>shadow, virtual, spot, point, VSM</sg:SearchTerms>
/// </funchints>
/// <paramhints name="screenUV">
///     <sg:DisplayName>Screen UV</sg:DisplayName>
/// </paramhints>
/// <paramhints name="lightPositionWS">
///     <sg:DisplayName>Light Position</sg:DisplayName>
/// </paramhints>
UNITY_EXPORT_REFLECTION float AgesShadowsLocal(float2 screenUV, float3 lightPositionWS)
{
    const float4 factors = _AgesVsmLocalShadowMask.SampleLevel(ages_point_clamp_sampler, screenUV, 0.0f);
    for (int i = 0; i < min(_AgesVsmLocalLightCount, 4); i++)
    {
        const float3 offset = _AgesVsmLocalLightPositions[i].xyz - lightPositionWS;
        if (dot(offset, offset) < 1e-4f)
            return factors[i];
    }
    return 1.0f;
}

#ifdef AGES_SHADOWS_DIRECTIONAL_LOOKUP
#define AGES_VSM_SAMPLING_ONLY
#include "Packages/com.twest.ages.shadows/Shaders/AgesVsmBindings.hlsl"
#include "Packages/com.twest.ages.shadows/Shaders/EpicDerived/ProjectionDirectional.hlsl"

// One hard sample of the main light's clipmap at a world position (1 = lit).
float AgesVsmSampleDirectional(float3 positionWS)
{
    const AgesVsmHandle handle = AgesVsmMakeHandle(_AgesVsmProjectionVsmId);
    const float3 lightDirection = AgesVsmGetProjection(handle).lightDirection;
    const float3 translatedWorld = positionWS + _AgesVsmViewPreViewHigh.xyz + _AgesVsmViewPreViewLow.xyz;
    // No surface normal here: bias as for a surface facing the light.
    const float bias = max(_AgesVsmViewBias.x,
        AgesVsmNormalBias() * 0.001f * (length(translatedWorld) * _AgesVsmViewBias.y + _AgesVsmViewBias.z));
    return AgesVsmSampleDirectional(handle, translatedWorld + lightDirection * bias, 0.0f, lightDirection);
}
#endif

#endif // AGES_SHADOWS_LOCAL_HLSL
