// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapProjectionCommon.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Size of a camera pixel on a local light's shadow map, shared by page marking
// and projection. Includer: AgesVsmViewConstants.hlsl and
// AgesVsmProjectionStructs.hlsl first.
#ifndef AGES_VSM_FOOTPRINT_HLSL
#define AGES_VSM_FOOTPRINT_HLSL

// Projected size of a camera pixel in shadow map texels.
float AgesVsmCalcPixelFootprintLocal(AgesVsmProjection projection, float3 shadowTranslatedWorld, float sceneDepth)
{
    const float radiusWorld = AgesVsmViewPixelRadiusWorld(sceneDepth);
    const float4 shadowUvz = mul(float4(shadowTranslatedWorld, 1.0f), projection.translatedWorldToShadowUv);
    const float4 radiusClipH = mul(float4(radiusWorld, 0.0f, shadowUvz.w, 1.0f), projection.shadowViewToClip);
    const float radiusClip = abs(radiusClipH.x / radiusClipH.w);
    return radiusClip * float(2 * AGES_VSM_VIRTUAL_RESOLUTION);
}

#endif // AGES_VSM_FOOTPRINT_HLSL
