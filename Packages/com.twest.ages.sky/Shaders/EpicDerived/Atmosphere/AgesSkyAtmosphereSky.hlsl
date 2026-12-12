// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/SkyAtmosphere.usf (SkyAtmosphereVS, PrepareOutput,
//             RenderSkyAtmosphereRayMarchingPS, GetLightDiskLuminance)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: UE's single pass is split into a sky function and an aerial
// perspective function; MSAA depth, alpha holdout/propagation, the cloud-depth
// variant and the debug passes are not ported.
//
// Both return rgb = pre-exposed luminance and a = grey transmittance of what is
// behind: blend as out = src.rgb + dst.rgb * src.a.
//
// Extra permutation macros: AGES_SKY_FAST_SKY (sky from the sky-view LUT),
// AGES_SKY_FAST_AP (aerial perspective from the volume), AGES_SKY_SUN_DISK. See
// AgesSkyAtmosphereIntegrate.hlsl for the others.

#ifndef AGES_SKY_ATMOSPHERE_SKY_HLSL
#define AGES_SKY_ATMOSPHERE_SKY_HLSL

#ifndef AGES_SKY_FAST_SKY
#define AGES_SKY_FAST_SKY 1
#endif
#ifndef AGES_SKY_FAST_AP
#define AGES_SKY_FAST_AP 1
#endif
#ifndef AGES_SKY_SUN_DISK
#define AGES_SKY_SUN_DISK 1
#endif

#include "AgesSkyAtmosphereIntegrate.hlsl"

// AGES-VARIANT AGES_SKY_FAST_SKY=0 AGES_SKY_FAST_AP=0
// AGES-VARIANT AGES_SKY_FAST_SKY=0 AGES_SKY_FAST_AP=0 AGES_SKY_SECOND_LIGHT=1 AGES_SKY_SAMPLE_LIGHT_SHADOW=1 AGES_SKY_SAMPLE_CLOUD_SHADOW=1 AGES_SKY_SAMPLE_CLOUD_SKY_AO=1 AGES_SKY_PER_PIXEL_NOISE=1

float4 AgesSkyPrepareOutput(float3 preExposedLuminance, float3 transmittance)
{
    // Stay well inside an fp10 target.
    return float4(min(preExposedLuminance, AGES_SKY_MAX_10BITS_FLOAT * 0.5), dot(transmittance, 1.0 / 3.0));
}

// Returns through ages_result so the function has one return.
void AgesSkySunDiskBody(float3 planetCenterToCamera, float3 worldDir, uint i, inout float3 ages_result)
{
    if (AgesSky.lights.illuminance_outer_space[i].w <= 0.0)
        { ages_result = 0.0; return; }
    // Not behind the planet. Captures leave the disc out: the light is already
    // evaluated analytically, and it would be counted twice.
    float t = AgesSkyRaySphereIntersectNearest(planetCenterToCamera, worldDir, float3(0.0, 0.0, 0.0), AgesSkyBottomRadiusKm());
    if (t >= 0.0 || AgesSky.view.frame.w != AGES_SKY_VIEW_MAIN)
        { ages_result = 0.0; return; }
    const float maxLightLuminance = 64000.0;
    float3 luminance = AgesSkyLightDiskLuminance(planetCenterToCamera, worldDir, i) * AgesSkyPreExposure();
    { ages_result = min(luminance, maxLightLuminance); return; }
}

float3 AgesSkySunDisk(float3 planetCenterToCamera, float3 worldDir, uint i)
{
    float3 ages_result = (float3)0;
    AgesSkySunDiskBody(planetCenterToCamera, worldDir, i, ages_result);
    return ages_result;
}

// Ray march from `worldPos` along `worldDir` with the view's sample counts.
AgesSkyScatteringResult AgesSkyMarchView(float2 pixelPos, float3 worldPos, float3 worldDir, bool hasOpaque, float3 opaqueCR,
                                         float viewDistanceScale)
{
    AgesSkyRay ray = AgesSkyDefaultRay();
    ray.pixelPos = pixelPos;
    ray.worldPos = worldPos;
    ray.worldDir = worldDir;
    ray.mieRayPhase = true;
    ray.multiScatteringLut = true;
    ray.viewPass = true;
    ray.hasOpaque = hasOpaque;
    ray.opaqueCR = opaqueCR;
    bool light0 = AgesSky.lights.illuminance_outer_space[0].w > 0.0;
    bool light1 = AgesSky.lights.illuminance_outer_space[1].w > 0.0;
    ray.light0Dir = light0 ? AgesSky.lights.direction[0].xyz : AgesSkyUp();
    ray.light1Dir = light1 ? AgesSky.lights.direction[1].xyz : AgesSkyUp();
    float3 factor = AgesSky.atmosphere.sky_ap_luminance_factor.rgb;
    ray.light0Illuminance = light0 ? AgesSky.lights.illuminance_outer_space[0].rgb * factor : 0.0;
    ray.light1Illuminance = light1 ? AgesSky.lights.illuminance_outer_space[1].rgb * factor : 0.0;
    ray.viewDistanceScale = viewDistanceScale;
    ray.preExposure = AgesSkyPreExposure();
    ray.sampling.variableSampleCount = true;
    ray.sampling.minSampleCount = AgesSky.atmosphere.sample_counts.x;
    ray.sampling.maxSampleCount = AgesSky.atmosphere.sample_counts.y;
    ray.sampling.distanceToSampleCountMaxInv = AgesSky.atmosphere.sample_counts.z; // AGES-AXIS-OK: packed constant
    return AgesSkyIntegrateScatteredLuminance(ray);
}

// The sky behind everything, for a pixel at far depth.
// Returns through ages_result so the function has one return.
void AgesSkyRenderSkyBody(float2 pixelPos, inout float4 ages_result)
{
    float2 uv = AgesSkyPixelToViewportUv(pixelPos);
    float3 originCR, worldDir;
    AgesSkyViewRay(uv, originCR, worldDir);
    float3 worldPos = AgesSkyCameraPlanetPosKm();
    if (AgesSkyIsOrthographic())
        worldPos += originCR * AgesSkyWorldToKm();

    float3 preExposedL = 0.0;
    float3 luminanceScale = AgesSky.atmosphere.sky_luminance_factor.rgb;
#if AGES_SKY_SUN_DISK
    preExposedL += AgesSkySunDisk(worldPos, worldDir, 0);
#if AGES_SKY_SECOND_LIGHT
    preExposedL += AgesSkySunDisk(worldPos, worldDir, 1);
#endif
#endif

#if AGES_SKY_FAST_SKY
    float viewHeight = length(worldPos);
    // The LUT is built for the camera; from space we march instead.
    if (viewHeight < AgesSkyTopRadiusKm() * AGES_SKY_PLANET_RADIUS_RATIO_SAFE_EDGE)
    {
        float3 worldDirLocal = AgesSkyWorldToSkyViewLocal(worldDir);
        float viewZenithCosAngle = worldDirLocal.z; // AGES-AXIS-OK: LUT referential, third axis is up by construction
        float3 localPos = float3(0.0, 0.0, viewHeight);
        bool intersectGround = AgesSkyRaySphereIntersectNearest(localPos, worldDirLocal, float3(0.0, 0.0, 0.0),
                                                                AgesSkyBottomRadiusKm()) >= 0.0;
        float2 lutUv = AgesSkyViewLutParamsToUv(intersectGround, viewZenithCosAngle, worldDirLocal, viewHeight);
        float3 skyLuminance = AGES_SKY_SAMPLE_LEVEL(AgesSkyViewLut, AgesSkyLinearClampSampler, lutUv, 0.0).rgb;
        preExposedL += skyLuminance * luminanceScale;
        { ages_result = AgesSkyPrepareOutput(preExposedL, 1.0); return; }
    }
#endif

    if (!AgesSkyMoveToTopAtmosphere(worldPos, worldDir))
        { ages_result = AgesSkyPrepareOutput(preExposedL, 1.0); return; }

    AgesSkyScatteringResult ss = AgesSkyMarchView(pixelPos, worldPos, worldDir, false, 0.0, 1.0);
    preExposedL += ss.L * luminanceScale;
    { ages_result = AgesSkyPrepareOutput(preExposedL, ss.transmittance); return; }
}

float4 AgesSkyRenderSky(float2 pixelPos)
{
    float4 ages_result = (float4)0;
    AgesSkyRenderSkyBody(pixelPos, ages_result);
    return ages_result;
}

// Aerial perspective over an opaque pixel with raw device depth `rawDepth`.
float4 AgesSkyAerialPerspective(float2 pixelPos, float rawDepth)
{
    const float4 none = float4(0.0, 0.0, 0.0, 1.0);
    if (AgesSky.atmosphere.radii.w <= 0.0 || AgesSky.atmosphere.sky_ap_luminance_factor.w <= 0.0)
        return none; // AGES-AXIS-OK: enabled and fog-show flags

    float2 uv = AgesSkyPixelToViewportUv(pixelPos);
    float3 positionCR = AgesSkyPositionFromDepth(uv, rawDepth);

#if AGES_SKY_FAST_AP
    float4 ap = AgesSkyAerialPerspectiveFromVolume(uv, positionCR);
    return AgesSkyPrepareOutput(ap.rgb, ap.aaa);
#else
    float3 originCR, worldDir;
    AgesSkyViewRay(uv, originCR, worldDir);
    float3 camPos = AgesSkyCameraPlanetPosKm();
    if (AgesSkyIsOrthographic())
        camPos += originCR * AgesSkyWorldToKm();

    // Start at the top of the atmosphere before testing the start depth.
    float3 worldPos = camPos;
    if (!AgesSkyMoveToTopAtmosphere(worldPos, worldDir))
        return none;

    float startDepthKm = AgesSky.atmosphere.ap_misc.y;
    if (length(AgesSkyCRToPlanetKm(positionCR) - camPos) <= startDepthKm)
        return none;
    worldPos += worldDir * startDepthKm;

    AgesSkyScatteringResult ss = AgesSkyMarchView(pixelPos, worldPos, worldDir, true, positionCR,
                                                  AgesSky.atmosphere.sky_luminance_factor.w);
    return AgesSkyPrepareOutput(ss.L, ss.transmittance);
#endif
}

// ---- entry points -------------------------------------------------------------------

// Full-screen triangle at the far plane.
// AGES-ENTRY vs
float4 AgesSkyFullscreenVS(uint vertexId : SV_VertexID) : SV_Position
{
    float2 p = float2(-1.0, -1.0);
    if (vertexId == 1)
        p = float2(-1.0, 3.0);
    if (vertexId == 2)
        p = float2(3.0, -1.0);
    return float4(p, AgesSky.view.exposure.z, 1.0); // AGES-AXIS-OK: far depth, not a vector
}

// AGES-ENTRY ps
float4 AgesSkySkyPS(float4 position : SV_Position) : SV_Target0
{
    if (!AgesSkyIsFarDepth(AGES_SKY_LOAD_SCENE_DEPTH(int2(position.xy))))
        discard;
    return AgesSkyRenderSky(position.xy);
}

// AGES-ENTRY ps
float4 AgesSkyAerialPerspectivePS(float4 position : SV_Position) : SV_Target0
{
    float rawDepth = AGES_SKY_LOAD_SCENE_DEPTH(int2(position.xy));
    if (AgesSkyIsFarDepth(rawDepth))
        discard;
    return AgesSkyAerialPerspective(position.xy, rawDepth);
}

#endif
