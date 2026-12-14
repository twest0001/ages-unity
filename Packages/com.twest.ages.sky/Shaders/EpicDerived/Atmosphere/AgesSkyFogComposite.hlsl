// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/HeightFogPixelShader.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: camera-relative positions come from the depth buffer and matrices; the
// composite is also a function of a position, for transparent materials; light
// shaft masks, water depth, cloud compositing, screen-space scattering, alpha
// propagation and the separate-composition compute path are not ported. Upsample
// jitter is not ported (UE's default is off). AGES adds the world boundary fog
// (ShaderLibrary/ages_sky_fog_boundary.hlsl) behind the height fog.
//
// Output: rgb = pre-exposed in-scattered luminance, a = transmittance. Blend as
// out = src.rgb + dst.rgb * src.a.
//
// Permutation macros: AGES_SKY_FOG_AERIAL_PERSPECTIVE (compose aerial perspective
// from the volume under the fog), AGES_SKY_FOG_LOCAL_VOLUMES (compose local fog
// volumes from their tile list), and AGES_SKY_FOG_MATCHES_VFOG.

#ifndef AGES_SKY_FOG_COMPOSITE_HLSL
#define AGES_SKY_FOG_COMPOSITE_HLSL

#ifndef AGES_SKY_FOG_AERIAL_PERSPECTIVE
#define AGES_SKY_FOG_AERIAL_PERSPECTIVE 1
#endif
#ifndef AGES_SKY_FOG_LOCAL_VOLUMES
#define AGES_SKY_FOG_LOCAL_VOLUMES 0
#endif

#include "AgesSkyHeightFogCommon.hlsl"
#include "../../../ShaderLibrary/ages_sky_fog_boundary.hlsl"
#if AGES_SKY_FOG_LOCAL_VOLUMES
#include "AgesSkyLocalFogCommon.hlsl"
#endif

// AGES-VARIANT AGES_SKY_FOG_AERIAL_PERSPECTIVE=0 AGES_SKY_FOG_MATCHES_VFOG=1
// AGES-VARIANT AGES_SKY_FOG_LOCAL_VOLUMES=1

// All fog between the camera and a camera-relative position that projects to
// `pixelPos`. `isSurface` is false for the sky behind everything, which already
// holds its atmosphere.
float4 AgesSkyFogAtPosition(float2 pixelPos, float3 positionCR, bool isSurface)
{
    float4 fog = AgesSkyCalculateHeightFog(positionCR); // zero densities give no fog
    fog = AgesSkyApplyFogBoundary(fog, positionCR); // AGES: world-anchored boundary fog, off unless enabled

#if AGES_SKY_FOG_AERIAL_PERSPECTIVE
    if (isSurface && AgesSky.atmosphere.ap_misc.z > 0.0) // AGES-AXIS-OK: packed apply-on-opaque flag
    {
        float4 ap = AgesSkyAerialPerspectiveFromVolume(AgesSkyPixelToViewportUv(pixelPos), positionCR);
        ap.rgb *= AgesSkyOneOverPreExposure();
        fog = AgesSkyApplyFogOverAerialPerspective(ap, fog);
    }
#endif

#if AGES_SKY_FOG_LOCAL_VOLUMES
    {
        float4 local = AgesSkyLocalFogAtPixel(pixelPos, positionCR);
        fog = float4(local.rgb + fog.rgb * local.a, local.a * fog.a);
    }
#endif

    fog = AgesSkyCombineVolumetricFog(fog, pixelPos, AgesSkyViewDepth(positionCR));
    fog.rgb *= AgesSkyPreExposure();
    return fog;
}

// The composite for one pixel of the opaque depth buffer.
float4 AgesSkyFogAtPixel(float2 pixelPos, float rawDepth)
{
    bool isSurface = !AgesSkyIsFarDepth(rawDepth);
    // An infinite reversed-Z projection puts the far depth at infinity.
    float depth = AgesSkyIsReversedZ() ? max(rawDepth, 1.0e-7) : min(rawDepth, 1.0 - 1.0e-7);
    float3 positionCR = AgesSkyPositionFromDepth(AgesSkyPixelToViewportUv(pixelPos), depth);
    return AgesSkyFogAtPosition(pixelPos, positionCR, isSurface);
}

// AGES-ENTRY ps
float4 AgesSkyFogPS(float4 position : SV_Position) : SV_Target0
{
    return AgesSkyFogAtPixel(position.xy, AGES_SKY_LOAD_SCENE_DEPTH(int2(position.xy)));
}

#endif
