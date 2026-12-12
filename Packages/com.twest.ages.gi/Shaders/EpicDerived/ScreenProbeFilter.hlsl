// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: <S>/<P>ScreenProbeFiltering.usf   (placeholders: docs/systems/gi/DESIGN.md section 1)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
//
// Spatial filter of screen probe radiance: the same direction in the four
// neighbouring probes, weighted by depth and by the angle between that direction
// and the way to the neighbour's hit. Run three times. Not ported: adaptive
// probes, the wider kernel for moving or disoccluded probes, extra AO.
// Included by ScreenProbeGather.hlsl, which declares the textures.
#ifndef AGES_GI_SCREEN_PROBE_FILTER_HLSL
#define AGES_GI_SCREEN_PROBE_FILTER_HLSL

static const float AgesGiFilterMaxRadianceHitAngle = 10.0 * 3.14159265358979 / 180.0;
static const float AgesGiFilterPositionWeightScale = 1000.0;

float AgesGiFilterPositionWeight(float probeDepth, float sceneDepth)
{
    float relative = abs(probeDepth - sceneDepth) / sceneDepth;
    return probeDepth > 0 ? exp2(-AgesGiFilterPositionWeightScale * (relative * relative)) : 0;
}

void AgesGiGatherNeighborRadiance(int2 neighbor, uint2 texel, float3 position, float3 direction, float depth,
                                  float hitDistance, inout float3 totalRadiance, inout float totalWeight)
{
    if (any(neighbor < 0) || any(neighbor >= (int2)_AgesGiProbeCount.xy)) return;
    float4 other = _AgesGiProbePosition.Load(int3(neighbor, 0));
    float positionWeight = AgesGiFilterPositionWeight(other.w, depth);
    if (positionWeight <= 0) return;

    float4 trace = _AgesGiProbeRadiance.Load(int3(neighbor * AGES_GI_PROBE_RES + int2(texel), 0));
    float neighborHit = trace.a;
    if (neighborHit < 0) return;

    // Clamp the neighbour's hit distance to our own: a long one makes a small
    // angle, which would bias towards distant light and lose contact shadows.
    if (hitDistance >= 0) neighborHit = min(neighborHit, hitDistance);
    float3 toHit = other.xyz + direction * neighborHit - position;
    float angle = acos(clamp(dot(toHit, direction) / max(length(toHit), 1e-6), -1.0, 1.0));
    float weight = positionWeight * (1.0 - saturate(angle / AgesGiFilterMaxRadianceHitAngle));

    totalRadiance += trace.rgb * weight;
    totalWeight += weight;
}

[numthreads(AGES_GI_PROBE_RES, AGES_GI_PROBE_RES, 1)]
void AgesGiFilterScreenProbes(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID)
{
    uint2 at = group.xy * AGES_GI_PROBE_RES + local.xy;
    float4 self = _AgesGiProbeRadiance.Load(int3(at, 0));
    float4 probe = _AgesGiProbePosition.Load(int3(group.xy, 0));
    // A direction below this probe's surface stays marked as not traced.
    if (probe.w <= 0 || self.a < 0)
    {
        _AgesGiProbeRadianceOut[at] = self;
        return;
    }
    float3 direction = AgesGiProbeDirection(local.xy);
    float3 totalRadiance = self.rgb;
    float totalWeight = 1;
    static const int2 offsets[4] = { int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1) };
    for (uint i = 0; i < 4; i++)
        AgesGiGatherNeighborRadiance(int2(group.xy) + offsets[i], local.xy, probe.xyz, direction, probe.w, self.a,
                                     totalRadiance, totalWeight);
    _AgesGiProbeRadianceOut[at] = float4(totalRadiance / totalWeight, self.a);
}

#endif // AGES_GI_SCREEN_PROBE_FILTER_HLSL
