// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/SkyAtmosphere.usf (RenderTransmittanceLutCS,
//             RenderMultiScatteredLuminanceLutCS, RenderSkyViewLutCS, RenderDistantSkyLightLutCS,
//             RenderCameraAerialPerspectiveVolumeCS)
//           Engine/Source/Runtime/Renderer/Private/SkyAtmosphereRendering.cpp (FUniformSphereSamplesBuffer)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: engine-neutral resources and constants; thread group sizes are fixed;
// the 64 sphere directions are generated in the kernel (same stratification, our
// hash); the distant sky light is integrated in a frame whose third axis is up;
// holdout and the separate Mie/Rayleigh volumes are not ported.
//
// Dispatch sizes (round up):
//   AgesSkyTransmittanceLutCS      transmittance LUT size / 8
//   AgesSkyMultiScatteringLutCS    multi-scattering LUT size / 8   (needs the transmittance LUT)
//   AgesSkyDistantSkyLightCS       1 group                         (needs both)
//   AgesSkyViewLutCS               sky-view LUT size / 8           (needs both, per view)
//   AgesSkyApVolumeCS              AP volume size / 4              (needs both, per view)
//
// Extra permutation macro: AGES_SKY_MS_HIGH_QUALITY (64 directions for multiple
// scattering instead of 2). See AgesSkyAtmosphereIntegrate.hlsl for the others.

#ifndef AGES_SKY_ATMOSPHERE_LUTS_HLSL
#define AGES_SKY_ATMOSPHERE_LUTS_HLSL

#ifndef AGES_SKY_MS_HIGH_QUALITY
#define AGES_SKY_MS_HIGH_QUALITY 0
#endif

#include "AgesSkyAtmosphereIntegrate.hlsl"

// AGES-VARIANT AGES_SKY_SECOND_LIGHT=1 AGES_SKY_MS_HIGH_QUALITY=1
// AGES-VARIANT AGES_SKY_SAMPLE_LIGHT_SHADOW=1 AGES_SKY_SAMPLE_CLOUD_SHADOW=1 AGES_SKY_SAMPLE_CLOUD_SKY_AO=1 AGES_SKY_PER_PIXEL_NOISE=1

#define AGES_SKY_SPHERE_GRID 8

// Stratified uniform direction `index` of 64 (third component along the frame's up).
float3 AgesSkySphereSample(uint index)
{
    float3 jitter = AgesSkyRandom3(uint3(index, 0x5eedu, 0xde4dc0deu));
    float u0 = (float(index % AGES_SKY_SPHERE_GRID) + jitter.x) / float(AGES_SKY_SPHERE_GRID);
    float u1 = (float(index / AGES_SKY_SPHERE_GRID) + jitter.y) / float(AGES_SKY_SPHERE_GRID);
    float a = 1.0 - 2.0 * u0;
    float b = sqrt(1.0 - a * a);
    float phi = 2.0 * AGES_SKY_PI * u1;
    return float3(b * cos(phi), b * sin(phi), a);
}

// A disabled light still needs a unit direction.
float3 AgesSkyAtmosphereLightDirection(uint i)
{
    return AgesSky.lights.illuminance_outer_space[i].w > 0.0 ? AgesSky.lights.direction[i].xyz : AgesSkyUp();
}

float3 AgesSkyAtmosphereLightIlluminance(uint i)
{
    return AgesSky.lights.illuminance_outer_space[i].rgb * AgesSky.lights.illuminance_outer_space[i].w *
           AgesSky.atmosphere.sky_ap_luminance_factor.rgb;
}

// ---- transmittance ----------------------------------------------------------------

[numthreads(8, 8, 1)]
void AgesSkyTransmittanceLutCS(uint3 threadId : SV_DispatchThreadID)
{
    float2 pixPos = float2(threadId.xy) + 0.5;
    float viewHeight, viewZenithCosAngle;
    AgesSkyTransmittanceUvToParams(pixPos * AgesSky.atmosphere.transmittance_lut_size.zw, viewHeight, viewZenithCosAngle);

    AgesSkyRay ray = AgesSkyDefaultRay();
    ray.pixelPos = pixPos;
    // A local frame: the medium is spherically symmetric.
    ray.worldPos = float3(0.0, 0.0, viewHeight);
    ray.worldDir = float3(0.0, sqrt(1.0 - viewZenithCosAngle * viewZenithCosAngle), viewZenithCosAngle);
    ray.lighting = false;
    ray.sampling.sampleCountIni = AgesSky.atmosphere.sample_counts.w;

    float3 transmittance = exp(-AgesSkyIntegrateScatteredLuminance(ray).opticalDepth);
    AgesSkyTransmittanceLutUav[threadId.xy] = float4(AgesSkyEncodeTransmittance(transmittance), 0.0);
}

// ---- multiple scattering -----------------------------------------------------------

[numthreads(8, 8, 1)]
void AgesSkyMultiScatteringLutCS(uint3 threadId : SV_DispatchThreadID)
{
    float2 pixPos = float2(threadId.xy) + 0.5;
    float4 size = AgesSky.atmosphere.multi_scattering_lut_size;
    float cosLightZenithAngle = (pixPos.x * size.z) * 2.0 - 1.0; // AGES-AXIS-OK: texel size, not a vector
    float bottomRadius = AgesSkyBottomRadiusKm();
    float viewHeight = bottomRadius + (pixPos.y * size.w) * (AgesSkyTopRadiusKm() - bottomRadius);

    AgesSkyRay ray = AgesSkyDefaultRay();
    ray.pixelPos = pixPos;
    ray.worldPos = float3(0.0, 0.0, viewHeight);
    ray.worldDir = float3(0.0, 0.0, 1.0); // AGES-AXIS-OK: local frame, third axis is up by construction
    ray.ground = true;
    ray.mieRayPhase = false;
    ray.light0Dir = float3(0.0, sqrt(saturate(1.0 - cosLightZenithAngle * cosLightZenithAngle)), cosLightZenithAngle);
    ray.light1Dir = float3(0.0, 0.0, 1.0);  // AGES-AXIS-OK: local frame, third axis is up by construction
    // A white unit light makes the LUT a transfer function, independent of the lights.
    ray.light0Illuminance = 1.0;
    ray.light1Illuminance = 0.0;
    ray.sampling.sampleCountIni = AgesSky.atmosphere.fast_sky_sample_counts.w;

    const float sphereSolidAngle = 4.0 * AGES_SKY_PI;
    const float isotropicPhase = 1.0 / sphereSolidAngle;

#if AGES_SKY_MS_HIGH_QUALITY
    float3 integratedIlluminance = 0.0;
    float3 multiScatAs1 = 0.0;
    const uint sampleCount = AGES_SKY_SPHERE_GRID * AGES_SKY_SPHERE_GRID;
    [loop]
    for (uint s = 0; s < sampleCount; ++s)
    {
        ray.worldDir = AgesSkySphereSample(s);
        AgesSkyScatteringResult r = AgesSkyIntegrateScatteredLuminance(ray);
        integratedIlluminance += r.L;
        multiScatAs1 += r.multiScatAs1;
    }
    float invCount = 1.0 / float(sampleCount);
    integratedIlluminance *= sphereSolidAngle * invCount;
    multiScatAs1 *= invCount;
#else
    // Up and down: cheap, loses a little energy.
    AgesSkyScatteringResult r0 = AgesSkyIntegrateScatteredLuminance(ray);
    ray.worldDir = -ray.worldDir;
    AgesSkyScatteringResult r1 = AgesSkyIntegrateScatteredLuminance(ray);
    float3 integratedIlluminance = (sphereSolidAngle / 2.0) * (r0.L + r1.L);
    float3 multiScatAs1 = 0.5 * (r0.multiScatAs1 + r1.multiScatAs1);
#endif
    float3 inScatteredLuminance = integratedIlluminance * isotropicPhase;

    // Orders 2 to 5 of scattering.
    float3 multiScatAs1Sqr = multiScatAs1 * multiScatAs1;
    float3 L = inScatteredLuminance *
               (1.0 + multiScatAs1 + multiScatAs1Sqr + multiScatAs1 * multiScatAs1Sqr + multiScatAs1Sqr * multiScatAs1Sqr);

    AgesSkyMultiScatteringLutUav[threadId.xy] = float4(L * AgesSky.atmosphere.radii.z, 0.0); // AGES-AXIS-OK: multi-scattering factor
}

// ---- distant sky light -------------------------------------------------------------

groupshared float3 AgesSkyGroupLuminance[64];

[numthreads(8, 8, 1)]
void AgesSkyDistantSkyLightCS(uint3 threadId : SV_DispatchThreadID)
{
    uint linearIndex = threadId.y * 8 + threadId.x;

    // A point above the planet's top along up, in a frame whose third axis is up.
    float3 axisX, axisY, axisUp;
    AgesSkyUpBasis(axisX, axisY, axisUp);
    float3 light0 = AgesSkyAtmosphereLightDirection(0);
    float3 light1 = AgesSkyAtmosphereLightDirection(1);

    AgesSkyRay ray = AgesSkyDefaultRay();
    ray.pixelPos = float2(threadId.xy) + 0.5;
    ray.worldPos = float3(0.0, 0.0, AgesSkyBottomRadiusKm() + AgesSky.atmosphere.ap_misc.w);
    ray.worldDir = AgesSkySphereSample(linearIndex);
    ray.mieRayPhase = false;
    ray.multiScatteringLut = true;
    ray.light0Dir = float3(dot(light0, axisX), dot(light0, axisY), dot(light0, axisUp));
    ray.light1Dir = float3(dot(light1, axisX), dot(light1, axisY), dot(light1, axisUp));
    ray.light0Illuminance = AgesSkyAtmosphereLightIlluminance(0);
    ray.light1Illuminance = AgesSkyAtmosphereLightIlluminance(1);
    ray.sampling.sampleCountIni = 10.0;

    AgesSkyGroupLuminance[linearIndex] =
        AgesSkyIntegrateScatteredLuminance(ray).L * AgesSky.atmosphere.sky_luminance_factor.rgb;

    // Parallel sum over the group.
    GroupMemoryBarrierWithGroupSync();
    if (linearIndex < 32)
        AgesSkyGroupLuminance[linearIndex] += AgesSkyGroupLuminance[linearIndex + 32];
    GroupMemoryBarrierWithGroupSync();
    if (linearIndex < 16)
        AgesSkyGroupLuminance[linearIndex] += AgesSkyGroupLuminance[linearIndex + 16];
    GroupMemoryBarrierWithGroupSync();
    if (linearIndex < 8)
        AgesSkyGroupLuminance[linearIndex] += AgesSkyGroupLuminance[linearIndex + 8];
    GroupMemoryBarrierWithGroupSync();
    if (linearIndex < 4)
        AgesSkyGroupLuminance[linearIndex] += AgesSkyGroupLuminance[linearIndex + 4];
    GroupMemoryBarrierWithGroupSync();
    if (linearIndex < 2)
        AgesSkyGroupLuminance[linearIndex] += AgesSkyGroupLuminance[linearIndex + 2];
    GroupMemoryBarrierWithGroupSync();

    if (linearIndex == 0)
    {
        float solidAngle = 4.0 * AGES_SKY_PI / 64.0;
        float3 illuminance = (AgesSkyGroupLuminance[0] + AgesSkyGroupLuminance[1]) * solidAngle;
        // Luminance of light scattered with a uniform phase function. Not pre-exposed.
        AgesSkyDistantSkyLightUav[0] = float4(illuminance / (4.0 * AGES_SKY_PI), 0.0);
    }
}

// ---- sky view ------------------------------------------------------------------------

[numthreads(8, 8, 1)]
void AgesSkyViewLutCS(uint3 threadId : SV_DispatchThreadID)
{
    float2 pixPos = float2(threadId.xy) + 0.5;
    float2 uv = pixPos * AgesSky.atmosphere.sky_view_lut_size.zw;

    // Work in the LUT referential: planet centre at the origin, third axis up.
    float viewHeight = length(AgesSkyCameraPlanetPosKm());

    AgesSkyRay ray = AgesSkyDefaultRay();
    ray.pixelPos = pixPos;
    ray.worldPos = float3(0.0, 0.0, viewHeight);
    ray.worldDir = AgesSkyViewLutUvToDirection(viewHeight, uv);

    if (!AgesSkyMoveToTopAtmosphere(ray.worldPos, ray.worldDir))
    {
        AgesSkyViewLutUav[threadId.xy] = float4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    ray.mieRayPhase = true;
    ray.multiScatteringLut = true;
    ray.viewPass = true;
    ray.skyViewFrame = true;
    ray.light0Dir = AgesSkyWorldToSkyViewLocal(AgesSkyAtmosphereLightDirection(0));
    ray.light1Dir = AgesSkyWorldToSkyViewLocal(AgesSkyAtmosphereLightDirection(1));
    ray.light0Illuminance = AgesSkyAtmosphereLightIlluminance(0);
    ray.light1Illuminance = AgesSkyAtmosphereLightIlluminance(1);
    ray.preExposure = AgesSkyPreExposure();
    ray.sampling.variableSampleCount = true;
    ray.sampling.minSampleCount = AgesSky.atmosphere.fast_sky_sample_counts.x;
    ray.sampling.maxSampleCount = AgesSky.atmosphere.fast_sky_sample_counts.y;
    ray.sampling.distanceToSampleCountMaxInv = AgesSky.atmosphere.fast_sky_sample_counts.z; // AGES-AXIS-OK: packed constant

    AgesSkyScatteringResult ss = AgesSkyIntegrateScatteredLuminance(ray);
    AgesSkyViewLutUav[threadId.xy] = float4(ss.L, dot(ss.transmittance, 1.0 / 3.0));
}

// ---- aerial perspective volume -------------------------------------------------------

[numthreads(4, 4, 4)]
void AgesSkyApVolumeCS(uint3 threadId : SV_DispatchThreadID)
{
    if (AgesSky.atmosphere.sky_ap_luminance_factor.w <= 0.0) // fog hidden
    {
        AgesSkyApVolumeUav[threadId] = float4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    float2 pixPos = float2(threadId.xy) + 0.5;
    float4 volumeSize = AgesSky.atmosphere.ap_volume_size;
    float2 uv = pixPos * volumeSize.zw;

    float3 originCR, worldDir;
    AgesSkyViewRay(uv, originCR, worldDir);
    float3 camPos = AgesSkyCameraPlanetPosKm();
    if (AgesSkyIsOrthographic())
        camPos += originCR * AgesSkyWorldToKm();

    if (AgesSky.view.frame.w == AGES_SKY_VIEW_SKY_CAPTURE)
    {
        // Latitude/longitude around up, v = sin(elevation).
        float2 unitUv = AgesSkyFromSubUvsToUnit(uv, volumeSize);
        float3 axisX, axisY, axisUp;
        AgesSkyUpBasis(axisX, axisY, axisUp);
        float sinPhi = 2.0 * unitUv.y - 1.0;
        float cosPhi = sqrt(max(0.0, 1.0 - sinPhi * sinPhi));
        float theta = 2.0 * AGES_SKY_PI * unitUv.x;
        float cosTheta = cos(theta);
        float sinTheta = sqrt(max(0.0, 1.0 - cosTheta * cosTheta)) * (theta > AGES_SKY_PI ? -1.0 : 1.0);
        worldDir = normalize((axisX * cosTheta + axisY * sinTheta) * cosPhi + axisUp * sinPhi);
    }

    float4 depthParams = AgesSky.atmosphere.ap_volume_depth; // slices, 1/slices, slice km, 1/slice km
    float startDepthKm = AgesSky.atmosphere.ap_misc.y;

    float slice = (float(threadId.z) + 0.5) * depthParams.y; // AGES-AXIS-OK: volume slice index
    slice *= slice; // squared distribution
    slice *= depthParams.x;

    float3 rayStartPos = camPos + startDepthKm * worldDir;
    float tMax = slice * depthParams.z; // AGES-AXIS-OK: slice length
    float3 voxelPos = rayStartPos + tMax * worldDir;
    float voxelHeight = length(voxelPos);
    float bottomRadius = AgesSkyBottomRadiusKm();

    bool underGround = voxelHeight < bottomRadius;

    float3 cameraToVoxel = voxelPos - camPos;
    float cameraToVoxelLen = length(cameraToVoxel);
    float3 cameraToVoxelDir = cameraToVoxel / cameraToVoxelLen;
    float planetNearT = AgesSkyRaySphereIntersectNearest(camPos, cameraToVoxelDir, float3(0.0, 0.0, 0.0), bottomRadius);
    bool belowHorizon = planetNearT > 0.0 && cameraToVoxelLen > planetNearT;

    if (belowHorizon || underGround)
    {
        camPos += normalize(camPos) * 0.02; // lift 20 m: avoids precision noise on the ground

        float3 voxelPosNorm = normalize(voxelPos);
        float3 camOnGround = normalize(camPos) * bottomRadius;
        float3 voxelOnGround = voxelPosNorm * bottomRadius;
        float3 voxelGroundToRayStart = camPos - voxelOnGround;
        if (belowHorizon && dot(normalize(voxelGroundToRayStart), voxelPosNorm) < 0.0001)
        {
            // Behind the planet: evaluate the mirrored point past the horizon.
            float3 middlePointOnGround = normalize(0.5 * (camOnGround + voxelOnGround)) * bottomRadius;
            voxelPos = camPos + 2.0 * (middlePointOnGround - camPos);
        }
        else if (underGround)
        {
            voxelPos = voxelPosNorm * bottomRadius;
        }

        worldDir = normalize(voxelPos - camPos);
        rayStartPos = camPos + startDepthKm * worldDir;
        tMax = length(voxelPos - rayStartPos);
    }
    float tMaxMax = tMax;

    if (length(rayStartPos) >= AgesSkyTopRadiusKm())
    {
        float3 prevPos = rayStartPos;
        if (!AgesSkyMoveToTopAtmosphere(rayStartPos, worldDir))
        {
            AgesSkyApVolumeUav[threadId] = float4(0.0, 0.0, 0.0, 1.0);
            return;
        }
        float lengthToAtmosphere = length(prevPos - rayStartPos);
        if (tMaxMax < lengthToAtmosphere)
        {
            AgesSkyApVolumeUav[threadId] = float4(0.0, 0.0, 0.0, 1.0);
            return;
        }
        tMaxMax = max(0.0, tMaxMax - lengthToAtmosphere);
    }

    AgesSkyRay ray = AgesSkyDefaultRay();
    ray.pixelPos = pixPos;
    ray.worldPos = rayStartPos;
    ray.worldDir = worldDir;
    ray.mieRayPhase = true;
    ray.multiScatteringLut = true;
    ray.viewPass = true;
    ray.light0Dir = AgesSkyAtmosphereLightDirection(0);
    ray.light1Dir = AgesSkyAtmosphereLightDirection(1);
    ray.light0Illuminance = AgesSkyAtmosphereLightIlluminance(0);
    ray.light1Illuminance = AgesSkyAtmosphereLightIlluminance(1);
    ray.viewDistanceScale = AgesSky.atmosphere.sky_luminance_factor.w;
    ray.tMaxMax = tMaxMax;
    ray.preExposure = AgesSkyPreExposure();
    ray.sampling.sampleCountIni = max(1.0, (float(threadId.z) + 1.0) * AgesSky.atmosphere.ap_misc.x); // AGES-AXIS-OK: volume slice index

    AgesSkyScatteringResult ss = AgesSkyIntegrateScatteredLuminance(ray);
    AgesSkyApVolumeUav[threadId] = float4(ss.L, dot(ss.transmittance, 1.0 / 3.0));
}

#endif
