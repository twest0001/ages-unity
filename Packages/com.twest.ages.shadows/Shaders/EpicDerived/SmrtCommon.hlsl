// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapSMRTCommon.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Shadow map ray tracing: shared types and settings. The blue noise textures of
// the original are replaced by hashed Hammersley points.
#ifndef AGES_VSM_SMRT_COMMON_HLSL
#define AGES_VSM_SMRT_COMMON_HLSL

#include "AgesVsmUniforms.hlsl"
#include "Common/AgesVsmRandom.hlsl"

struct AgesVsmSmrtSample
{
    bool  valid;
    float sampleDepth;
    float referenceDepth;       // always set, also when the sample is invalid
    float extrapolateSlope;
    bool  resetExtrapolation;   // the samples now come from another map
};

struct AgesVsmSmrtResult
{
    bool  validHit;
    float hitDepth;             // if validHit
};

struct AgesVsmSmrtTraceSettings
{
    int   adaptiveRayCount;
    int   rayCount;
    int   samplesPerRay;
    float extrapolateMaxSlope;
    float texelDitherScale;
};

AgesVsmSmrtTraceSettings AgesVsmGetSmrtTraceSettingsDirectional()
{
    AgesVsmSmrtTraceSettings settings;
    settings.adaptiveRayCount = AgesVsmSmrtAdaptiveRayCount();
    settings.rayCount = AgesVsmSmrtRayCountDirectional();
    settings.samplesPerRay = AgesVsmSmrtSamplesPerRayDirectional();
    settings.extrapolateMaxSlope = AgesVsmSmrtExtrapolateMaxSlopeDirectional();
    settings.texelDitherScale = AgesVsmSmrtTexelDitherScaleDirectional();
    return settings;
}

AgesVsmSmrtTraceSettings AgesVsmGetSmrtTraceSettingsLocal()
{
    AgesVsmSmrtTraceSettings settings;
    settings.adaptiveRayCount = AgesVsmSmrtAdaptiveRayCount();
    settings.rayCount = AgesVsmSmrtRayCountLocal();
    settings.samplesPerRay = AgesVsmSmrtSamplesPerRayLocal();
    settings.extrapolateMaxSlope = AgesVsmSmrtExtrapolateMaxSlopeLocal();
    settings.texelDitherScale = AgesVsmSmrtTexelDitherScaleLocal();
    return settings;
}

// xy picks the ray, zw the texel dither.
float4 AgesVsmGetRandomSample(uint2 pixelPos, uint timeIndex, uint sampleIndex, uint maxSampleCount)
{
    const uint2 seed0 = AgesVsmRand3Pcg16(int3(int2(pixelPos), int(timeIndex % 8u))).xy;
    const uint2 seed1 = AgesVsmRand3Pcg16(int3(int2(pixelPos) + 17, int(timeIndex % 8u))).xy;
    const uint count = max(maxSampleCount, 1u);
    return float4(AgesVsmHammersley16(sampleIndex, count, seed0), AgesVsmHammersley16(sampleIndex, count, seed1));
}

#endif // AGES_VSM_SMRT_COMMON_HLSL
