// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: <S>/<P>RadianceCache.usf (probe radiance filter with gather)
//           (placeholders: docs/systems/gi/DESIGN.md section 1)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
//
// Filter of a traced probe with the same direction of its six neighbours in the
// clipmap, rejecting neighbours that a wall separates from it. It runs on the
// newest traces, before the temporal blend. Changed: no probe depth atlas of its
// own (the trace atlas keeps the hit distance in alpha, negative for a miss), no
// sky visibility, and a neighbour inside geometry is rejected instead of one
// that sees back faces.
//   AgesGiRcFilter  dispatch (count, T, T), writes the ray buffer
// Included by RadianceCacheUpdate.hlsl, which declares the resources.
#ifndef AGES_GI_RADIANCE_CACHE_FILTER_HLSL
#define AGES_GI_RADIANCE_CACHE_FILTER_HLSL

#define AGES_GI_RC_FILTER_MAX_HIT_ANGLE 0.2     // radians

float4 AgesGiRcTraceTexel(uint probe, uint2 texel)
{
    return _AgesGiRcTraceRead.Load(int3(AgesGiRcTileOrigin(probe) + 1 + texel, 0));
}

// Whether the probe's trace toward `to` stops short of it.
bool AgesGiRcOccluded(uint probe, float3 to)
{
    uint res = (uint)_AgesGiRcInfo.y;
    uint2 texel = min((uint2)(AgesGiSphereToSquare(normalize(to)) * res), res - 1);
    float stored = AgesGiRcTraceTexel(probe, texel).a;
    return stored > 0 && stored * stored < dot(to, to);
}

[numthreads(8, 8, 1)]
void AgesGiRcFilter(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID)
{
    uint res = (uint)_AgesGiRcInfo.y;
    uint2 texel = group.yz * 8 + local.xy;
    if (any(texel >= res)) return;
    uint index = _AgesGiProbeTraces[group.x];
    AgesGiProbe probe = _AgesGiProbes[index];

    float4 own = AgesGiRcTraceTexel(index, texel);
    float3 lighting = own.rgb;
    float totalWeight = 1;
    float3 direction = AgesGiRcRayDirection(texel);

    uint level = (probe.flags >> AGES_GI_PROBE_LEVEL_SHIFT) & 0xffu;
    AgesGiClipmap clipmap = _AgesGiClipmaps[level];
    int3 cell;
    if (AgesGiClipmapCell(clipmap, probe.position, cell))
    {
        const int3 offsets[6] = { int3(-1, 0, 0), int3(1, 0, 0), int3(0, -1, 0), int3(0, 1, 0), int3(0, 0, -1), int3(0, 0, 1) };
        for (uint i = 0; i < 6; i++)
        {
            int3 other = cell + offsets[i];
            if (any(other < 0) || any(other >= (int)clipmap.resolution)) continue;
            uint neighbor = _AgesGiIndirection[AgesGiIndirectionIndex(clipmap, level, other)];
            if (neighbor == AGES_GI_INVALID_INDEX) continue;
            AgesGiProbe n = _AgesGiProbes[neighbor];
            if (!(n.flags & AGES_GI_PROBE_TRACED)) continue;    // no stored traces yet
            float d, voxel; int sdfLevel;
            if (AgesGiDistance(n.position, d, voxel, sdfLevel))
            {
                if (d < 0) continue;
            }

            // Each probe must see the point the other's ray starts toward.
            float offset = 2 * clipmap.cellSize;
            if (AgesGiRcOccluded(index, n.position + offset * direction - probe.position)) continue;
            if (AgesGiRcOccluded(neighbor, probe.position + offset * direction - n.position)) continue;

            float4 theirs = AgesGiRcTraceTexel(neighbor, texel);
            // Clamp the neighbour's hit distance to our own, to keep contact shadows.
            float hitDistance = abs(theirs.a);
            if (theirs.a > 0) hitDistance = min(hitDistance, abs(own.a));
            float3 toHit = n.position + direction * hitDistance - probe.position;
            float angle = acos(clamp(dot(toHit, direction) / max(length(toHit), 1e-6), -1.0, 1.0));
            float weight = 1 - saturate(angle / AGES_GI_RC_FILTER_MAX_HIT_ANGLE);

            lighting += theirs.rgb * weight;
            totalWeight += weight;
        }
    }
    _AgesGiRcRays[group.x * res * res + texel.y * res + texel.x] = float4(lighting / totalWeight, own.a);
}

#endif // AGES_GI_RADIANCE_CACHE_FILTER_HLSL
