// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/HeightFogCommon.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: heights are measured along the constants' up axis; project settings
// became constants or the AGES_SKY_FOG_MATCHES_VFOG macro (the engine sets it to 1
// when the height fog block has AGES_SKY_FOG_MATCH_VOLUMETRIC); the sky light capture is the fog cubemap
// binding; mobile, planar reflection clip plane, vertex fogging, holdout and
// higher-order froxel filtering paths are not ported.

#ifndef AGES_SKY_HEIGHT_FOG_COMMON_HLSL
#define AGES_SKY_HEIGHT_FOG_COMMON_HLSL

#ifndef AGES_SKY_FOG_MATCHES_VFOG
#define AGES_SKY_FOG_MATCHES_VFOG 0
#endif

#include "AgesSkyAtmosphereCommon.hlsl"

// How much of the sky atmosphere's light the height fog takes, 0 without one.
float AgesSkyHeightFogAtmosphereContribution()
{
    return AgesSky.atmosphere.radii.w > 0.0 ? AgesSky.atmosphere.ground_albedo.w : 0.0;
}

// Fog colour for a ray of `cameraToReceiver` (camera-relative, host units).
float3 AgesSkyFogInscatteringColor(float3 cameraToReceiver, float cameraToReceiverLength)
{
    float3 inscattering = AgesSky.height_fog.color.rgb;

    if (AgesSky.height_fog.params3.z > 0.0) // AGES-AXIS-OK: packed flag, an inscattering cubemap is bound
    {
        float4 textureParams = AgesSky.height_fog.inscattering_texture;
        float fadeAlpha = saturate(cameraToReceiverLength * textureParams.x + textureParams.y);

        // Rotate the lookup about up.
        float3 up = AgesSkyUp();
        float sinAngle = AgesSky.height_fog.cubemap_rotation.x;
        float cosAngle = AgesSky.height_fog.cubemap_rotation.y;
        float3 lookup = cameraToReceiver * cosAngle + cross(up, cameraToReceiver) * sinAngle +
                        up * (dot(up, cameraToReceiver) * (1.0 - cosAngle));

        float3 directionalColor = AGES_SKY_SAMPLE_LEVEL(AgesSkyFogInscatteringCubemap, AgesSkyLinearClampSampler, lookup, 0.0).rgb;
        float3 nonDirectionalColor =
            AGES_SKY_SAMPLE_LEVEL(AgesSkyFogInscatteringCubemap, AgesSkyLinearClampSampler, lookup, textureParams.z).rgb; // AGES-AXIS-OK: packed mip count
        inscattering *= lerp(nonDirectionalColor, directionalColor, fadeAlpha);
    }

    if (AgesSky.height_fog.sky_ambient_scale.w > 0.0)
    {
        float contribution = AgesSkyHeightFogAtmosphereContribution();
        if (contribution > 0.0)
        {
            float3 skyAmbient = AgesSky.height_fog.sky_ambient_scale.rgb * contribution * AgesSkyDistantSkyLightLuminance();
#if AGES_SKY_FOG_MATCHES_VFOG
            skyAmbient *= AgesSky.height_fog.volumetric_albedo.rgb;
#endif
            inscattering += skyAmbient;
        }
    }
    return inscattering;
}

// Line integral of exp(-falloff * height) along the ray, per unit length.
float AgesSkyFogLineIntegral(float fogHeightFalloff, float rayDirectionUp, float rayOriginTerms)
{
    float falloff = max(-127.0, fogHeightFalloff * rayDirectionUp);
    float lineIntegral = (1.0 - exp2(-falloff)) / falloff;
    float ln2 = log(2.0);
    float lineIntegralTaylor = ln2 - (0.5 * ln2 * ln2) * falloff; // around 0
    return rayOriginTerms * (abs(falloff) > 0.01 ? lineIntegral : lineIntegralTaylor);
}

// One light's lobe towards the viewer.
float3 AgesSkyFogDirectionalLobe(float3 rayDirection, float3 lightDirection, float3 lightColor)
{
#if AGES_SKY_FOG_MATCHES_VFOG
    return lightColor * AgesSkyHenyeyGreensteinPhase(AgesSky.height_fog.volumetric.z, dot(-rayDirection, lightDirection)); // AGES-AXIS-OK: packed phase g
#else
    return lightColor * pow(saturate(dot(rayDirection, lightDirection)), AgesSky.height_fog.directional_color.w);
#endif
}

// rgb: in-scattered luminance (not pre-exposed), a: transmittance, for the
// camera-relative receiver. Nothing before `excludeDistance` is fogged.
float4 AgesSkyExponentialHeightFog(float3 worldPositionRelativeToCamera, float excludeDistance)
{
    float3 up = AgesSkyUp();
    float3 cameraToReceiver = worldPositionRelativeToCamera;

    float4 params = AgesSky.height_fog.params;
    float4 params2 = AgesSky.height_fog.params2;
    float4 params3 = AgesSky.height_fog.params3;

    float minFogOpacity = AgesSky.height_fog.color.w;
    float cameraHeight = AgesSkyHeight(0.0);
    float observerHeight = min(cameraHeight, params.z); // AGES-AXIS-OK: packed maximum observer height

    // End distance, measured in the horizontal plane.
    float endDistance = AgesSky.height_fog.inscattering_texture.w;
    float3 horizontal = cameraToReceiver - up * dot(cameraToReceiver, up);
    float horizontalLengthSqr = dot(horizontal, horizontal);
    if (endDistance > 0.0 && horizontalLengthSqr > endDistance * endDistance)
        cameraToReceiver *= endDistance / sqrt(max(1.0, horizontalLengthSqr));

    cameraToReceiver += up * (cameraHeight - observerHeight); // compensate the observer clamp
    float lengthSqr = dot(cameraToReceiver, cameraToReceiver);
    float lengthInv = rsqrt(max(lengthSqr, 0.00000001));
    float cameraToReceiverLength = lengthSqr * lengthInv;
    float3 rayDirection = cameraToReceiver * lengthInv;

    float rayOriginTerms = params.x;
    float rayOriginTermsSecond = params2.x;
    float rayLength = cameraToReceiverLength;
    float rayDirectionUp = dot(cameraToReceiver, up);

    excludeDistance = max(excludeDistance, params.w);
    if (excludeDistance > 0.0)
    {
        float excludeTime = excludeDistance * lengthInv;
        float cameraToExclusionUp = excludeTime * rayDirectionUp;
        float exclusionHeight = observerHeight + cameraToExclusionUp;
        float exclusionToReceiverUp = rayDirectionUp - cameraToExclusionUp;

        // Integrate from the exclusion point instead of the camera.
        rayLength = (1.0 - excludeTime) * cameraToReceiverLength;
        rayDirectionUp = exclusionToReceiverUp;

        float exponent = max(-127.0, params.y * (exclusionHeight - params3.y));
        rayOriginTerms = params3.x * exp2(-exponent);
        float exponentSecond = max(-127.0, params2.y * (exclusionHeight - params2.w));
        rayOriginTermsSecond = params2.z * exp2(-exponentSecond); // AGES-AXIS-OK: packed second layer density
    }

    float lineIntegralShared = AgesSkyFogLineIntegral(params.y, rayDirectionUp, rayOriginTerms) +
                               AgesSkyFogLineIntegral(params2.y, rayDirectionUp, rayOriginTermsSecond);
    float lineIntegral = lineIntegralShared * rayLength;

    float3 inscatteringColor = AgesSkyFogInscatteringColor(cameraToReceiver, cameraToReceiverLength);
    float3 directionalInscattering = 0.0;

    // Directional inscattering: a negative start distance turns it off, and a
    // cubemap replaces it.
    float directionalStart = AgesSky.height_fog.directional_light.w;
    if (directionalStart >= 0.0 && params3.z == 0.0) // AGES-AXIS-OK: packed cubemap flag
    {
        bool hasAtmosphere = AgesSky.atmosphere.radii.w > 0.0;
        float contribution = AgesSkyHeightFogAtmosphereContribution();
        float3 baseColor = AgesSky.height_fog.directional_color.rgb;
        float3 lobe = 0.0;

        [loop]
        for (uint i = 0; i < 2; ++i)
        {
            bool enabled = AgesSky.lights.illuminance_outer_space[i].w > 0.0;
            // The first light's term also carries the fog's own colour.
            if (i == 1 && !(enabled && hasAtmosphere))
                break;

            float3 groundIlluminance = enabled ? AgesSky.lights.illuminance_outer_space[i].rgb * AgesSky.lights.ground_transmittance[i].rgb : 0.0;
#if AGES_SKY_FOG_MATCHES_VFOG
            float3 color = baseColor + contribution * groundIlluminance;
#else
            float3 color = baseColor + contribution * groundIlluminance / (4.0 * AGES_SKY_PI);
#endif
            float3 lightDirection = hasAtmosphere && enabled ? AgesSky.lights.direction[i].xyz : AgesSky.height_fog.directional_light.xyz;
            lobe += AgesSkyFogDirectionalLobe(rayDirection, lightDirection, color);
        }

        float startDistance = AGES_SKY_FOG_MATCHES_VFOG ? 0.0 : directionalStart;
        float directionalLineIntegral = lineIntegralShared * max(rayLength - startDistance, 0.0);
        float directionalFogFactor = saturate(exp2(-directionalLineIntegral));
        directionalInscattering = lobe * (1.0 - directionalFogFactor);
    }

    // The sky light capture affecting the fog colour.
    float captureStrength = AgesSky.height_fog.cubemap_rotation.z; // AGES-AXIS-OK: packed strength
    if (captureStrength > 0.0 && AgesSky.view.frame.w == AGES_SKY_VIEW_MAIN)
    {
        float mip = AgesSkyCubemapMipFromRoughness(AgesSky.height_fog.cubemap_rotation.w,
                                                   AgesSky.height_fog.inscattering_texture.z); // AGES-AXIS-OK: packed mip count
        float3 captureColor = AGES_SKY_SAMPLE_LEVEL(AgesSkyFogInscatteringCubemap, AgesSkyLinearClampSampler, cameraToReceiver, mip).rgb;
        directionalInscattering = lerp(directionalInscattering, 0.0, captureStrength);
        inscatteringColor = lerp(inscatteringColor, captureColor, captureStrength);
    }

#if AGES_SKY_FOG_MATCHES_VFOG
    directionalInscattering *= AgesSky.height_fog.volumetric_albedo.rgb;
#endif

    float fogFactor = max(saturate(exp2(-lineIntegral)), minFogOpacity);

    if (params3.w > 0.0 && cameraToReceiverLength > params3.w) // cutoff distance
    {
        fogFactor = 1.0;
        directionalInscattering = 0.0;
    }

    return float4(inscatteringColor * (1.0 - fogFactor) + directionalInscattering, fogFactor);
}

// Height fog for a receiver, leaving out the range volumetric fog covers.
float4 AgesSkyCalculateHeightFog(float3 worldPositionRelativeToCamera)
{
    float excludeDistance = 0.0;
    if (AgesSky.height_fog.volumetric.w > 0.0)
    {
        // Volumetric fog reaches its maximum distance along view depth, so the
        // distance along the ray to that plane is longer off axis.
        float cosAngle = dot(normalize(worldPositionRelativeToCamera), AgesSky.view.view_forward.xyz);
        float invCosAngle = cosAngle > 0.001 ? rcp(cosAngle) : 0.0;
        excludeDistance = AgesSky.height_fog.volumetric_albedo.w * invCosAngle;
    }
    return AgesSkyExponentialHeightFog(worldPositionRelativeToCamera, excludeDistance);
}

// ---- froxel volume addressing ------------------------------------------------------

// Volume UV for a viewport pixel position and view depth.
float3 AgesSkyVolumetricFogUv(float2 pixelPos, float viewDepth)
{
    float zSlice = AgesSkyZSliceFromDepth(AgesSky.volumetric_fog.grid_z_params.xyz, viewDepth) /
                   float(AgesSky.volumetric_fog.resource_grid.z); // AGES-AXIS-OK: froxel depth slice count
    float2 uv = min(pixelPos * AgesSky.volumetric_fog.sv_pos_to_volume_uv.xy, AgesSky.volumetric_fog.sv_pos_to_volume_uv.zw);
    return float3(uv, zSlice);
}

// Volumetric fog in front of `globalFog` (rgb not pre-exposed, a transmittance).
float4 AgesSkyCombineVolumetricFog(float4 globalFog, float2 pixelPos, float viewDepth)
{
    float4 lookup = float4(0.0, 0.0, 0.0, 1.0);
    if (AgesSky.height_fog.volumetric.w > 0.0)
    {
        lookup = AGES_SKY_SAMPLE_LEVEL(AgesSkyFogVolume, AgesSkyLinearClampSampler, AgesSkyVolumetricFogUv(pixelPos, viewDepth), 0.0);
        lookup.rgb *= AgesSkyOneOverPreExposure(); // stored pre-exposed

        // Nothing in front of the start distance; the soft fade happens in the
        // final integration.
        float startDistance = AgesSky.height_fog.volumetric.x;
        lookup = lerp(float4(0.0, 0.0, 0.0, 1.0), lookup, saturate((viewDepth - startDistance) * 100000000.0)); // AGES-AXIS-OK: step function, not a unit
    }
    return float4(lookup.rgb + globalFog.rgb * lookup.a, lookup.a * globalFog.a);
}

#endif
