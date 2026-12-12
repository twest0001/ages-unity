// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: <S>/<P>ScreenProbeGather.usf (uniform upsample weights, full
//           resolution jitter) and <S>/<P>ScreenProbeCommon.ush (screen tile
//           jitter); placeholders: docs/systems/gi/DESIGN.md section 1
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
//
// Where the screen probes sit this frame, and how a pixel weights the four
// around it. Not ported: adaptive probes, foliage weight, stochastic picking.
// The includer declares _AgesGiSceneDepth and _AgesGiProbePosition (xyz world,
// w linear depth, 0 invalid).
#ifndef AGES_GI_SCREEN_PROBE_INTERPOLATION_HLSL
#define AGES_GI_SCREEN_PROBE_INTERPOLATION_HLSL

#include "AgesGiSampling.hlsl"

// -10000 times the engine's default strengths 1 and 0.1.
#define AGES_GI_PROBE_DEPTH_WEIGHT -10000.0
#define AGES_GI_PROBE_DEPTH_WEIGHT_FALLBACK -1000.0
#define AGES_GI_MIN_PROBE_WEIGHT 0.01

uint2 AgesGiScreenTileJitter()
{
    return uint2(AgesGiHammersley16(AgesGiFrame() % 8, 8, 0) * AGES_GI_PROBE_SPACING);
}

float AgesGiPlaneRelative2(float3 position, float3 normal, float depth, float3 other)
{
    float relative = abs(dot(other - position, normal)) / depth;
    return relative * relative;
}

// A per pixel offset of the lookup, kept only if it stays on the pixel's plane.
float2 AgesGiProbeLookupJitter(uint2 pixel, float3 position, float3 normal, float depth)
{
    float width = lerp(1.0, 0.5, saturate((depth - AgesGiMetres(5)) / AgesGiMetres(5)));
    float2 offset = (AgesGiRandom2(uint3(pixel, AgesGiFrame())) * 2 - 1) * AGES_GI_PROBE_SPACING * width;
    uint2 at = (uint2)clamp(pixel + 0.5 + offset, 0, _AgesGiScreenSize.xy - 1);
    float atDepth = _AgesGiSceneDepth.Load(int3(at, 0));
    if (AgesGiIsSky(atDepth)) return 0;
    float3 other = AgesGiWorldFromDepth((at + 0.5) * _AgesGiScreenSize.zw, atDepth);
    return exp2(-1000000.0 * AgesGiPlaneRelative2(position, normal, depth, other)) > 0.01 ? offset : 0;
}

// Weights for the probes first, first + (1,0), (0,1) and (1,1). They sum to 1,
// or to 0 when none of the four fits even the loose depth test.
void AgesGiScreenProbeWeights(float2 coord, float2 offset, float3 position, float3 normal, float depth,
                              out int2 first, out float4 weights)
{
    uint2 full = (uint2)clamp(coord - (float2)AgesGiScreenTileJitter() + offset, 0, _AgesGiScreenSize.xy - 1);
    int2 probes = (int2)_AgesGiProbeCount.xy;
    first = max(min((int2)(full / AGES_GI_PROBE_SPACING), probes - 2), 0);
    // Expanded by one pixel, so no probe's weight is zero when others are rejected.
    float2 f = ((float2)full - first * AGES_GI_PROBE_SPACING + 1) / (AGES_GI_PROBE_SPACING + 2);

    float4 close = 0, loose = 0;
    for (uint i = 0; i < 4; i++)
    {
        uint2 corner = uint2(i & 1u, i >> 1);
        float4 probe = _AgesGiProbePosition.Load(int3(min(first + (int2)corner, probes - 1), 0));
        if (probe.w <= 0) continue;
        float bilinear = (corner.x ? f.x : 1 - f.x) * (corner.y ? f.y : 1 - f.y);
        float relative2 = AgesGiPlaneRelative2(position, normal, depth, probe.xyz);
        close[i] = bilinear * exp2(AGES_GI_PROBE_DEPTH_WEIGHT * relative2);
        loose[i] = bilinear * exp2(AGES_GI_PROBE_DEPTH_WEIGHT_FALLBACK * relative2);
    }
    weights = dot(close, 1) >= AGES_GI_MIN_PROBE_WEIGHT ? close : loose;
    float total = dot(weights, 1);
    weights = total >= AGES_GI_MIN_PROBE_WEIGHT ? weights / total : 0;
}

#endif // AGES_GI_SCREEN_PROBE_INTERPOLATION_HLSL
