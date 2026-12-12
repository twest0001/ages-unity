// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/DistanceFieldShadowingShared.ush (ShadowRayTraceThroughCulledObjects);
//           Engine/Shaders/Private/Common.ush (LineBoxIntersect)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: a plain object range (the caller culls); no scatter-tile path or
// subsurface transmission; radii are arguments in host units.
#ifndef AGES_SDF_EPIC_SHADOW_HLSL
#define AGES_SDF_EPIC_SHADOW_HLSL

#include "ages_sdf_mesh.hlsl"

#define AGES_SDF_INSTANCE_NO_SHADOW_BIT 2u
#define AGES_SDF_SHADOW_STEPS 32u

// Entry and exit times, 0..1 along the segment.
float2 AgesSdfLineBoxIntersect(float3 rayStart, float3 rayEnd, float3 boxMin, float3 boxMax)
{
    const float3 inverse = 1.0f / (rayEnd - rayStart);
    const float3 first = (boxMin - rayStart) * inverse;
    const float3 second = (boxMax - rayStart) * inverse;
    const float3 closest = min(first, second);
    const float3 furthest = max(first, second);
    return saturate(float2(max(closest.x, max(closest.y, closest.z)),    // AGES-AXIS-OK: box space
                           min(furthest.x, min(furthest.y, furthest.z))));  // AGES-AXIS-OK: box space
}

// Visibility (0 shadowed, 1 lit) of the segment past objects [0, objectCount)
// for a light of the given tangent of half angle. UE uses sphere radii of
// 0.4 cm to 5 m: pass them in host units.
float AgesSdfSoftShadow(float3 rayStart, float3 rayEnd, float tanLightAngle, float minSphereRadius, float maxSphereRadius,
                        uint objectCount)
{
    float minConeVisibility = 1.0f;
    [loop] for (uint index = 0; index < objectCount; ++index)
    {
        const AgesSdfGpuObject o = _AgesSdfObjects[index];
        if (o.info.y == 0u || (o.info.z & AGES_SDF_INSTANCE_NO_SHADOW_BIT) != 0u) continue; // AGES-AXIS-OK: z holds the instance flags

        const float3 volumeStart = AgesSdfAffine(o.world_to_volume[0], o.world_to_volume[1], o.world_to_volume[2], rayStart);
        const float3 volumeEnd = AgesSdfAffine(o.world_to_volume[0], o.world_to_volume[1], o.world_to_volume[2], rayEnd);
        float3 direction = volumeEnd - volumeStart;
        const float rayLength = length(direction);
        direction /= rayLength;

        // The largest scale, so the penumbra is not over-widened under movement.
        const float worldToVolume = 1.0f / max(o.volume_scale.x, max(o.volume_scale.y, o.volume_scale.z)); // AGES-AXIS-OK: scales
        const float volumeMin = minSphereRadius * worldToVolume;
        float volumeMax = maxSphereRadius * worldToVolume;
        const float selfShadowScale = 1.0f / max(asfloat(o.info.w) * worldToVolume, 0.0001f);
        const float3 extent = o.volume_extent_bias.xyz;
        const float coneAtObject = min(tanLightAngle * max(dot(-volumeStart, direction), 0.0f), volumeMax);
        const float2 times = AgesSdfLineBoxIntersect(volumeStart, volumeEnd, -extent - coneAtObject, extent + coneAtObject);
        if (times.x >= times.y) continue;

        const bool twoSided = o.volume_extent_bias.w < 0.0f;
        const float expandDistance = abs(o.volume_extent_bias.w);
        const AgesSdfGpuAssetMip mip = _AgesSdfAssetMips[o.info.x + (AGES_SDF_NUM_MIPS - o.info.y)];
        // A brick that was not stored reads as the largest distance: keep the cone inside it.
        float maxEncoded = mip.scale.w + mip.add.w;
        if (twoSided) maxEncoded -= expandDistance;
        volumeMax = min(volumeMax, maxEncoded);

        float time = times.x * rayLength;
        const float minStep = 1.0f / float(4u * AGES_SDF_SHADOW_STEPS);
        uint steps = 0;
        [loop] for (; steps < AGES_SDF_SHADOW_STEPS; ++steps)
        {
            const float3 p = volumeStart + direction * time;
            const float3 clamped = clamp(p, -extent, extent);
            float distance = AgesSdfSampleMesh(clamped, mip) + length(clamped - p);
            // Thicken thin two-sided meshes, but not at the start of the trace.
            if (twoSided) distance -= expandDistance * saturate(time / max(2.0f * expandDistance, 1.0e-6f));

            const float selfShadowVisibility = 1.0f - saturate(time * selfShadowScale);
            const float radius = clamp(tanLightAngle * time, volumeMin, volumeMax);
            minConeVisibility = min(minConeVisibility, max(saturate(distance / radius), selfShadowVisibility));

            time += max(abs(distance), minStep);
            if (minConeVisibility < 0.01f || time > times.y * rayLength) break;
        }
        // Running out of steps counts as shadowed.
        minConeVisibility = min(minConeVisibility, 1.0f - float(steps) / float(AGES_SDF_SHADOW_STEPS));
        if (minConeVisibility < 0.01f) return 0.0f;
    }
    return minConeVisibility;
}

#endif
