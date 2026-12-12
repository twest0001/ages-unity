// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/LocalFogVolumes/LocalFogVolumeCommon.ush,
//           Engine/Shaders/Private/VolumetricFog.usf (local fog in material setup),
//           Engine/Source/Runtime/Renderer/Private/LocalFogVolumeRendering.cpp (record packing)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Local fog volumes: spheres holding a radial and a height-falloff medium,
// integrated analytically along the view ray, listed per screen tile.
//
// Changes: records are read from a structured buffer; positions are
// camera-relative host units; the lights come from the constants and the sky
// light hook; scattering added to volumetric fog is per host unit.

#ifndef AGES_SKY_LOCAL_FOG_COMMON_HLSL
#define AGES_SKY_LOCAL_FOG_COMMON_HLSL

#include "AgesSkyEpicCommon.hlsl"
#include "AgesSkyParticipatingMedia.hlsl"

// ---- records --------------------------------------------------------------------

struct AgesSkyFogVolumeData
{
    float3 centerCR;
    float radius;          // host units; the volume is the unit sphere scaled by it
    float3 localOfAxis0;   // volume-local direction of host axis 0, over the radius
    float3 localOfAxis1;
    float3 localOfAxis2;
    float startDistance;
    float radialExtinction; // unit-sphere space, per metre of radius
    float heightExtinction;
    float heightFalloff;
    float heightOffset;
    float3 emissive;
    float3 albedo;
    float phaseG;
};

float2 AgesSkyUnpackHalf2(uint packed)
{
    return float2(f16tof32(packed), f16tof32(packed >> 16));
}

// Three unsigned small floats: 11, 11 and 10 bits, five of exponent each.
float3 AgesSkyUnpackR11G11B10(uint packed)
{
    return float3(f16tof32((packed >> 17) & 0x7FF0u),
                  f16tof32((packed >> 6) & 0x7FF0u),
                  f16tof32((packed << 5) & 0x7FE0u));
}

AgesSkyFogVolumeData AgesSkyLoadFogVolume(uint index)
{
    AgesSkyGpuFogVolume record = AgesSkyLocalFogInstances[index];
    AgesSkyFogVolumeData volume;

    volume.centerCR = asfloat(record.data0.xyz);
    volume.radius = asfloat(record.data0.w);

    // Two rows of the inverse rotation; the third is their cross product.
    float2 a = AgesSkyUnpackHalf2(record.data1.x);
    float2 b = AgesSkyUnpackHalf2(record.data1.y);
    float2 c = AgesSkyUnpackHalf2(record.data1.z); // AGES-AXIS-OK: third packed word
    float3 row0 = float3(a, b.x);
    float3 row1 = float3(b.y, c);
    float invRadius = rcp(volume.radius);
    volume.localOfAxis0 = row0 * invRadius;
    volume.localOfAxis1 = row1 * invRadius;
    volume.localOfAxis2 = cross(row0, row1) * invRadius;
    volume.startDistance = asfloat(record.data1.w);

    float3 densities = AgesSkyUnpackR11G11B10(record.data2.x);
    volume.radialExtinction = densities.x;
    volume.heightExtinction = densities.y;
    volume.heightFalloff = densities.z; // AGES-AXIS-OK: third packed value
    volume.emissive = AgesSkyUnpackR11G11B10(record.data2.y);

    uint albedoPhase = record.data2.z; // AGES-AXIS-OK: third packed word
    volume.albedo = float3(albedoPhase & 0xFFu, (albedoPhase >> 8) & 0xFFu, (albedoPhase >> 16) & 0xFFu) / 255.0;
    volume.phaseG = float(albedoPhase >> 24) / 255.0;
    volume.heightOffset = asfloat(record.data2.w);
    return volume;
}

// Host-space vector to the volume's unit-sphere space, whose third component is
// the volume's up.
float3 AgesSkyToFogVolumeSpace(AgesSkyFogVolumeData volume, float3 v)
{
    float hostAxis2 = v.z; // AGES-AXIS-OK: host component, mapped by the record's rows
    return v.x * volume.localOfAxis0 + v.y * volume.localOfAxis1 + hostAxis2 * volume.localOfAxis2;
}

// ---- analytic integral ------------------------------------------------------------

// Coverage (1 - transmittance) of a ray segment through a volume, in its unit
// space. With extinction equal to scattering this is also the share of in-
// scattered and emitted light.
float AgesSkyFogVolumeCoverage(AgesSkyFogVolumeData volume, float3 rayStart, float3 rayDirection, float rayLength)
{
    float radialOpticalDepth = 0.0;
    float heightOpticalDepth = 0.0;

    if (volume.radialExtinction > 0.0)
    {
        // Density falls off as 1 - d^2 from the centre of the unit sphere
        // (see iquilezles.org/articles/spheredensity).
        float b = dot(rayDirection, rayStart);
        float c = dot(rayStart, rayStart) - 1.0;
        float h = b * b - c;
        if (h >= 0.0)
        {
            h = sqrt(h);
            float length0 = max(-b - h, 0.0);
            float length1 = min(max(-b + h, 0.0), rayLength);
            float length0Sqr = length0 * length0;
            float length1Sqr = length1 * length1;
            float integral0 = -(c * length0 + b * length0Sqr + length0Sqr * length0 / 3.0);
            float integral1 = -(c * length1 + b * length1Sqr + length1Sqr * length1 / 3.0);
            radialOpticalDepth = max(0.0, volume.radialExtinction * (integral1 - integral0) * 0.75);
        }
    }

    if (volume.heightExtinction > 0.0)
    {
        // Density falls off exponentially along the volume's up
        // (see iquilezles.org/articles/fog).
        float startHeight = rayStart.z - volume.heightOffset; // AGES-AXIS-OK: volume-local up
        float rayUp = rayDirection.z;                         // AGES-AXIS-OK: volume-local up
        const float safeThreshold = 0.0001;
        float safeRayUp = abs(rayUp) < safeThreshold ? (rayUp >= 0.0 ? safeThreshold : -safeThreshold) : rayUp;

        float factor0 = max(-80.0, startHeight * volume.heightFalloff); // keeps exp finite
        float factor1 = safeRayUp * rayLength * volume.heightFalloff;
        heightOpticalDepth = (volume.heightExtinction / (volume.heightFalloff * safeRayUp)) *
                             (exp(-factor0) - exp(-(factor0 + factor1)));
    }

    // Combine the two coverages, which softens the edge of the height fog.
    float radial = exp(-radialOpticalDepth);
    float height = exp(-heightOpticalDepth);
    float opticalDepth = -log(1.0 - (1.0 - radial) * (1.0 - height));

    return 1.0 - exp(-opticalDepth * volume.radius * AgesSkyWorldToMeters());
}

// Light scattered and emitted toward the viewer by a fully covering volume.
float3 AgesSkyFogVolumeInScattering(AgesSkyFogVolumeData volume, float3 rayDirection)
{
    // The first atmosphere light, matching volumetric fog.
    float3 sun = AgesSky.lights.illuminance_outer_space[0].rgb * AgesSky.lights.ground_transmittance[0].rgb *
                 (AgesSky.lights.illuminance_outer_space[0].w > 0.0 ? 1.0 : 0.0);
    float cosTheta = dot(rayDirection, AgesSky.lights.direction[0].xyz);
    float3 inScattering = sun * AgesSkyHenyeyGreensteinPhase(-volume.phaseG, cosTheta);

    // Sky light, with no occlusion: the integral is analytic.
    AgesSkyLightSH sh = ages_sky_sky_light_sh();
    float3 n = rayDirection * -volume.phaseG;
    inScattering += max(float3(dot(sh.r.xyz, n) + sh.r.w, dot(sh.g.xyz, n) + sh.g.w, dot(sh.b.xyz, n) + sh.b.w), 0.0);

    return inScattering * volume.albedo + volume.emissive;
}

// ---- evaluation along a view ray ----------------------------------------------------

// In-scattered luminance (rgb, not pre-exposed) and transmittance (a) of one
// volume between the ray origin and `targetCR`. Distances below
// `excludeDistance` along the ray belong to volumetric fog and are skipped.
float4 AgesSkyFogVolumeContribution(uint index, float3 originCR, float3 direction, float3 targetCR, float excludeDistance)
{
    AgesSkyFogVolumeData volume = AgesSkyLoadFogVolume(index);
    float invRadius = rcp(volume.radius);

    float3 targetU = AgesSkyToFogVolumeSpace(volume, targetCR - volume.centerCR);
    float3 originU = AgesSkyToFogVolumeSpace(volume, originCR - volume.centerCR);
    float3 directionU = normalize(AgesSkyToFogVolumeSpace(volume, direction));

    float2 t = AgesSkyRayIntersectSphere(originU, directionU, float4(0.0, 0.0, 0.0, 1.0));

    // In front of the camera and the start distance, and not behind the surface.
    float startDistance = max(AgesSky.local_fog.params.x, volume.startDistance);
    t = max(t, startDistance * invRadius);
    t = min(t, length(targetU - originU));
    t = max(t, excludeDistance * invRadius);

    float rayLength = max(0.0, t.y - t.x);
    if (!(rayLength > 0.0))
    {
        return float4(0.0, 0.0, 0.0, 1.0);
    }

    float coverage = AgesSkyFogVolumeCoverage(volume, originU + directionU * t.x, directionU, rayLength);
    return float4(AgesSkyFogVolumeInScattering(volume, direction) * coverage, 1.0 - coverage);
}

// All volumes of a tile, in the record order (far to near). With
// `excludeVolumetric`, the range covered by volumetric fog is left to it.
float4 AgesSkyLocalFogInTile(uint2 tile, float3 targetCR, bool excludeVolumetric)
{
    float4 result = float4(0.0, 0.0, 0.0, 1.0);
    uint count = AGES_SKY_LOAD(AgesSkyLocalFogTiles, int4(tile, 0, 0)).x;
    if (count == 0)
    {
        return result;
    }

    float3 originCR = 0.0;
    float3 direction;
    if (AgesSkyIsOrthographic())
    {
        direction = AgesSky.view.view_forward.xyz;
        originCR = targetCR - direction * AgesSkyViewDepth(targetCR);
    }
    else
    {
        direction = normalize(targetCR);
    }

    float excludeDistance = 0.0;
    if (excludeVolumetric && AgesSky.local_fog.params.z > 0.0 && // AGES-AXIS-OK: packed into-volumetric flag
        AgesSky.height_fog.volumetric.w > 0.0)
    {
        // Volumetric fog reaches its max distance along the view axis.
        float cosAngle = dot(direction, AgesSky.view.view_forward.xyz);
        excludeDistance = cosAngle > 0.0001 ? AgesSky.volumetric_fog.grid_z_params.w / cosAngle : 0.0;
    }

    [loop] for (uint i = 0; i < count; ++i)
    {
        uint index = AGES_SKY_LOAD(AgesSkyLocalFogTiles, int4(tile, i + 1, 0)).x;
        float4 volume = AgesSkyFogVolumeContribution(index, originCR, direction, targetCR, excludeDistance);
        result = float4(result.rgb * volume.a + volume.rgb, result.a * volume.a);
    }
    return result;
}

uint2 AgesSkyLocalFogTileOfPixel(float2 pixelPos)
{
    uint2 tile = uint2(max(pixelPos, 0.0)) / max(AgesSky.local_fog.counts.y, 1u);
    return min(tile, uint2(AgesSky.local_fog.counts.z, AgesSky.local_fog.counts.w) - 1); // AGES-AXIS-OK: tile counts
}

// For the fog composite and transparent materials.
float4 AgesSkyLocalFogAtPixel(float2 pixelPos, float3 positionCR)
{
    if (AgesSky.local_fog.counts.x == 0)
    {
        return float4(0.0, 0.0, 0.0, 1.0);
    }
    return AgesSkyLocalFogInTile(AgesSkyLocalFogTileOfPixel(pixelPos), positionCR, true);
}

// ---- volumetric fog material ----------------------------------------------------------

// Adds the volumes' medium at a froxel centre to its scattering, extinction and
// emissive (all per host unit). `front` and `back` are the froxel's near and far
// face centres.
void AgesSkyLocalFogMaterial(float3 positionCR, float3 frontCR, float3 backCR,
                             inout float3 scattering, inout float extinction, inout float3 emissive)
{
    if (AgesSky.local_fog.counts.x == 0)
    {
        return;
    }

    float distanceBack = AgesSkyIsOrthographic() ? AgesSkyViewDepth(backCR) : length(backCR);
    if (!(distanceBack > AgesSky.local_fog.params.x))
    {
        return;
    }
    float distanceFront = AgesSkyIsOrthographic() ? AgesSkyViewDepth(frontCR) : length(frontCR);

    float4 clip = mul(AgesSky.view.cr_to_clip, float4(positionCR, 1.0));
    float2 pixel = saturate(AgesSkyNdcToUv(clip.xy / clip.w)) * AgesSky.view.viewport.xy;
    uint2 tile = AgesSkyLocalFogTileOfPixel(pixel);

    // The quality value is a density per centimetre.
    float maxDensityPerMetre = AgesSky.volumetric_fog.depth_offset.z * 100.0; // AGES-AXIS-OK: packed max density

    uint count = AGES_SKY_LOAD(AgesSkyLocalFogTiles, int4(tile, 0, 0)).x;
    [loop] for (uint i = 0; i < count; ++i)
    {
        uint index = AGES_SKY_LOAD(AgesSkyLocalFogTiles, int4(tile, i + 1, 0)).x;
        AgesSkyFogVolumeData volume = AgesSkyLoadFogVolume(index);

        float startDistance = max(AgesSky.local_fog.params.x, volume.startDistance);
        if (distanceBack < startDistance)
        {
            continue;
        }
        // Ease in across the froxel that contains the start distance.
        float soft = 1.0;
        if (distanceFront < startDistance && startDistance < distanceBack)
        {
            soft = (distanceBack - startDistance) / max(1e-6, distanceBack - distanceFront);
        }

        float3 positionU = AgesSkyToFogVolumeSpace(volume, positionCR - volume.centerCR);
        float sphereFade = saturate(1.0 - length(positionU));
        if (sphereFade <= 0.0)
        {
            continue;
        }

        float heightExtinction = volume.heightExtinction *
            exp(-volume.heightFalloff * (positionU.z - volume.heightOffset)); // AGES-AXIS-OK: volume-local up
        // The 0.82 exponent brings the voxels closer to the analytic integral.
        float radialExtinction = volume.radialExtinction * pow(sphereFade, 0.82);

        // Combine as the analytic path does, through the two coverages.
        float a = exp(-heightExtinction);
        float b = exp(-radialExtinction);
        float perMetre = max(0.0, -log(a - a * b + b));
        float perUnit = min(maxDensityPerMetre, perMetre) * soft * AgesSkyWorldToMeters();

        scattering += perUnit * volume.albedo;
        extinction += perUnit;
        emissive += perUnit * volume.emissive;
    }
}

#endif
