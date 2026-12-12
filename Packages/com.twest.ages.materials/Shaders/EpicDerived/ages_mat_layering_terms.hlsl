// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/ShadingCommon.ush, Engine/Shaders/Private/ParticipatingMediaCommon.ush,
// Engine/Shaders/Private/Substrate/Substrate.ush (parameter blending: layering and coverage)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: lengths in metres, no engine types, thin-slab transmittance for one
// direction only.
#ifndef AGES_MAT_LAYERING_TERMS_HLSL
#define AGES_MAT_LAYERING_TERMS_HLSL

// Surfaces seen after layering two slabs of uncorrelated coverage.
struct AgesMatLayeringInfo
{
    float topAndBottom;
    float onlyBottom;
    float onlyTop;
    float surfaceTop;
    float coverage;
};

AgesMatLayeringInfo AgesMatVerticalLayeringInfo(float topCoverage, float bottomCoverage)
{
    AgesMatLayeringInfo info;
    info.topAndBottom = topCoverage * bottomCoverage;
    info.onlyBottom = (1.0f - topCoverage) * bottomCoverage;
    info.onlyTop = (1.0f - bottomCoverage) * topCoverage;
    info.surfaceTop = topCoverage;
    info.coverage = info.surfaceTop + info.onlyBottom;
    return info;
}

// How far to move a slab's parameters towards a foreground slab mixed into it:
// the mix, weighted by the coverage of both.
float AgesMatCoverageNormalMix(float backgroundCoverage, float foregroundCoverage, float mixValue)
{
    const float back = saturate(backgroundCoverage);
    const float fore = saturate(foregroundCoverage);
    const float m = saturate(mixValue);
    return (fore * m) / max(0.00001f, fore * m + back * (1.0f - m));
}

// The cosine of the view ray after it refracts into a slab whose index follows
// from f0. Without it the path through a slab grows without bound at grazing
// angles and layered edges turn too dark.
float AgesMatRefractedNoV(float f0, float NoV)
{
    const float ior = 2.0f / (1.0f - sqrt(clamp(f0, 0.0f, 0.99f))) - 1.0f;
    const float eta = 1.0f / ior;
    return sqrt(saturate(1.0f - eta * eta * (1.0f - NoV * NoV)));
}

// Beer-Lambert along a path through a slab; meanFreePath and thickness in metres.
float3 AgesMatSlabTransmittance(float3 meanFreePath, float thickness, float NoV)
{
    const float pathLength = thickness / max(0.0001f, abs(NoV));
    return exp(-pathLength / max(meanFreePath, 0.000000000001f));
}

#endif
