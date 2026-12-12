// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/SkyAtmosphere.usf (SingleScatteringResult, SamplingSetup,
//             IntegrateSingleScatteredLuminance, SkyAtmosphereNoise)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: the ray is described by one struct; compile-time pass switches became
// fields of it; light shadow maps (including the virtual shadow map path), cloud
// shadows and cloud sky occlusion go through engine hooks; the separate
// Mie-only/Rayleigh-only outputs and tracing against a cloud depth texture are
// not ported; noise is interleaved gradient noise.
//
// Permutation macros (0 or 1):
//   AGES_SKY_SECOND_LIGHT          atmosphere light 1 contributes
//   AGES_SKY_SAMPLE_LIGHT_SHADOW   volumetric shadows from the lights' shadow maps
//   AGES_SKY_SAMPLE_CLOUD_SHADOW   clouds shadow the atmosphere
//   AGES_SKY_SAMPLE_CLOUD_SKY_AO   clouds occlude multiple scattering
//   AGES_SKY_PER_PIXEL_NOISE       dither the sample position per pixel

#ifndef AGES_SKY_ATMOSPHERE_INTEGRATE_HLSL
#define AGES_SKY_ATMOSPHERE_INTEGRATE_HLSL

#ifndef AGES_SKY_SECOND_LIGHT
#define AGES_SKY_SECOND_LIGHT 0
#endif
#ifndef AGES_SKY_SAMPLE_LIGHT_SHADOW
#define AGES_SKY_SAMPLE_LIGHT_SHADOW 0
#endif
#ifndef AGES_SKY_SAMPLE_CLOUD_SHADOW
#define AGES_SKY_SAMPLE_CLOUD_SHADOW 0
#endif
#ifndef AGES_SKY_SAMPLE_CLOUD_SKY_AO
#define AGES_SKY_SAMPLE_CLOUD_SKY_AO 0
#endif
#ifndef AGES_SKY_PER_PIXEL_NOISE
#define AGES_SKY_PER_PIXEL_NOISE 0
#endif

#include "AgesSkyAtmosphereCommon.hlsl"

#define AGES_SKY_DEFAULT_SAMPLE_OFFSET 0.3

struct AgesSkySampling
{
    bool variableSampleCount;
    float sampleCountIni;            // when not variable
    float minSampleCount;
    float maxSampleCount;
    float distanceToSampleCountMaxInv; // per km
};

struct AgesSkyRay
{
    float2 pixelPos;
    float3 worldPos;          // km from the planet centre, in the ray's frame
    float3 worldDir;
    bool ground;              // add the light bounced off the planet
    bool lighting;            // false: only optical depth is wanted
    bool mieRayPhase;         // false: uniform phase
    bool multiScatteringLut;  // add multiple scattering from the LUT
    bool viewPass;            // sample shadows and per-pixel noise
    bool skyViewFrame;        // worldPos/worldDir are in the sky-view LUT referential
    bool hasOpaque;           // stop at opaqueCR
    float3 opaqueCR;          // camera-relative position of the opaque surface
    float3 light0Dir;
    float3 light1Dir;
    float3 light0Illuminance;
    float3 light1Illuminance;
    float viewDistanceScale;  // aerial perspective view distance scale
    float tMaxMax;            // km
    float preExposure;
    AgesSkySampling sampling;
};

struct AgesSkyScatteringResult
{
    float3 L;             // luminance
    float3 opticalDepth;
    float3 transmittance;
    float3 multiScatAs1;
};

AgesSkyRay AgesSkyDefaultRay()
{
    AgesSkyRay ray = (AgesSkyRay)0;
    ray.lighting = true;
    ray.viewDistanceScale = 1.0;
    ray.tMaxMax = 9000000.0;
    ray.preExposure = 1.0;
    return ray;
}

float3 AgesSkyMultipleScattering(float3 worldPos, float lightZenithCosAngle)
{
    float bottomRadius = AgesSkyBottomRadiusKm();
    float2 uv = saturate(float2(lightZenithCosAngle * 0.5 + 0.5,
                                (length(worldPos) - bottomRadius) / (AgesSkyTopRadiusKm() - bottomRadius)));
    return AGES_SKY_SAMPLE_LEVEL(AgesSkyMultiScatteringLut, AgesSkyLinearClampSampler, uv, 0.0).rgb;
}

float AgesSkyAtmosphereNoise(float2 pixelPos)
{
#if AGES_SKY_PER_PIXEL_NOISE
    if (AgesSky.view.frame.w != AGES_SKY_VIEW_MAIN)
        return AGES_SKY_DEFAULT_SAMPLE_OFFSET;
    return AgesSkyInterleavedGradientNoise(pixelPos, float(AgesSky.view.frame.y));
#else
    return AGES_SKY_DEFAULT_SAMPLE_OFFSET;
#endif
}

// Shadowing of light `lightIndex` at a sample, from the engine's shadow maps and clouds.
float AgesSkySampleShadow(float3 shadowPosKm, uint lightIndex)
{
    float shadow = 1.0;
#if AGES_SKY_SAMPLE_LIGHT_SHADOW
    shadow *= ages_sky_sample_light_shadow(AgesSkyPlanetKmToCR(shadowPosKm), lightIndex);
#endif
#if AGES_SKY_SAMPLE_CLOUD_SHADOW
    shadow *= saturate(ages_sky_sample_cloud_shadow(AgesSkyPlanetKmToCR(shadowPosKm), lightIndex));
#endif
    return shadow;
}

// All positions are relative to the planet centre.
// Single-return wrapper: the body below returns early through the out parameter.
void AgesSkyIntegrateScatteredLuminanceBody(AgesSkyRay ray, inout AgesSkyScatteringResult result)
{
    result.L = 0.0;
    result.opticalDepth = 0.0;
    result.transmittance = 1.0;
    result.multiScatAs1 = 0.0;

    float3 worldPos = ray.worldPos;
    float3 worldDir = ray.worldDir;
    float bottomRadius = AgesSkyBottomRadiusKm();
    float topRadius = AgesSkyTopRadiusKm();

    if (dot(worldPos, worldPos) <= bottomRadius * bottomRadius)
        return; // inside the planet

    // Trace to the ground, or else to the far side of the atmosphere.
    float3 planetO = float3(0.0, 0.0, 0.0);
    float tMax = 0.0;
    float tBottom = 0.0;
    float2 solB = AgesSkyRayIntersectSphere(worldPos, worldDir, float4(planetO, bottomRadius));
    float2 solT = AgesSkyRayIntersectSphere(worldPos, worldDir, float4(planetO, topRadius));

    bool noBottomIntersection = all(solB < 0.0);
    bool noTopIntersection = all(solT < 0.0);
    if (noTopIntersection)
        return;
    if (noBottomIntersection)
    {
        tMax = max(solT.x, solT.y);
    }
    else
    {
        // A negative solution means the origin is inside the planet: tBottom = 0.
        tBottom = max(0.0, min(solB.x, solB.y));
        tMax = tBottom;
    }

    if (ray.hasOpaque)
    {
        float3 traceStartToSurfaceKm = AgesSkyCRToPlanetKm(ray.opaqueCR) - worldPos;
        float tDepth = length(traceStartToSurfaceKm);
        // Surfaces below the planet surface get the aerial perspective of the ground.
        if (tDepth < tMax)
            tMax = tDepth;
        // The surface is in front of the atmosphere boundary the ray starts on.
        if (dot(worldDir, traceStartToSurfaceKm) < 0.0)
            return;
    }
    tMax = min(tMax, ray.tMaxMax);

    float sampleCount = ray.sampling.sampleCountIni;
    float sampleCountFloor = sampleCount;
    float tMaxFloor = tMax;
    if (ray.sampling.variableSampleCount)
    {
        sampleCount = lerp(ray.sampling.minSampleCount, ray.sampling.maxSampleCount,
                           saturate(tMax * ray.sampling.distanceToSampleCountMaxInv));
        sampleCountFloor = floor(sampleCount);
        tMaxFloor = tMax * sampleCountFloor / sampleCount; // the last whole step
    }
    float dt = tMax / sampleCount;

    const float uniformPhase = 1.0 / (4.0 * AGES_SKY_PI);
    float miePhaseG = AgesSky.atmosphere.mie_extinction.w;
    float cosTheta = dot(ray.light0Dir, worldDir);
    float miePhaseValueLight0 = AgesSkyHenyeyGreensteinPhase(miePhaseG, -cosTheta); // worldDir points inwards
    float rayleighPhaseValueLight0 = AgesSkyRayleighPhase(cosTheta);
#if AGES_SKY_SECOND_LIGHT
    cosTheta = dot(ray.light1Dir, worldDir);
    float miePhaseValueLight1 = AgesSkyHenyeyGreensteinPhase(miePhaseG, -cosTheta);
    float rayleighPhaseValueLight1 = AgesSkyRayleighPhase(cosTheta);
#endif

    float3 L = 0.0;
    float3 throughput = 1.0;
    float3 opticalDepth = 0.0;
    float t = 0.0;

    float3 exposedLight0Illuminance = ray.light0Illuminance * ray.preExposure;
#if AGES_SKY_SECOND_LIGHT
    float3 exposedLight1Illuminance = ray.light1Illuminance * ray.preExposure;
#endif

    float pixelNoise = ray.viewPass ? AgesSkyAtmosphereNoise(ray.pixelPos) : AGES_SKY_DEFAULT_SAMPLE_OFFSET;

    [loop]
    for (float sampleI = 0.0; sampleI < sampleCount; sampleI += 1.0)
    {
        if (ray.sampling.variableSampleCount)
        {
            // Squared distribution of samples within the range.
            float t0 = sampleI / sampleCountFloor;
            float t1 = (sampleI + 1.0) / sampleCountFloor;
            t0 = t0 * t0;
            t1 = t1 * t1;
            t0 = tMaxFloor * t0;
            t1 = t1 > 1.0 ? tMax : tMaxFloor * t1;
            t = t0 + (t1 - t0) * pixelNoise;
            dt = t1 - t0;
        }
        else
        {
            t = tMax * (sampleI + pixelNoise) / sampleCount;
        }
        float3 P = worldPos + t * worldDir;
        float pHeight = length(P);

        AgesSkyMediumSample medium = AgesSkySampleAtmosphereMedium(P);
        float3 sampleOpticalDepth = medium.extinction * dt * ray.viewDistanceScale;
        float3 sampleTransmittance = exp(-sampleOpticalDepth);
        opticalDepth += sampleOpticalDepth;

        if (!ray.lighting)
        {
            throughput *= sampleTransmittance;
            continue;
        }

        float3 upVector = P / pHeight;
        float light0ZenithCosAngle = dot(ray.light0Dir, upVector);
        float3 transmittanceToLight0 = AgesSkyTransmittanceFromLut(pHeight, light0ZenithCosAngle);
        float3 phaseTimesScattering0 = ray.mieRayPhase
            ? medium.scatteringMie * miePhaseValueLight0 + medium.scatteringRay * rayleighPhaseValueLight0
            : medium.scattering * uniformPhase;
#if AGES_SKY_SECOND_LIGHT
        float light1ZenithCosAngle = dot(ray.light1Dir, upVector);
        float3 transmittanceToLight1 = AgesSkyTransmittanceFromLut(pHeight, light1ZenithCosAngle);
        float3 phaseTimesScattering1 = ray.mieRayPhase
            ? medium.scatteringMie * miePhaseValueLight1 + medium.scatteringRay * rayleighPhaseValueLight1
            : medium.scattering * uniformPhase;
#endif

        float3 multiScatteredLuminance0 = 0.0;
#if AGES_SKY_SECOND_LIGHT
        float3 multiScatteredLuminance1 = 0.0;
#endif
        if (ray.multiScatteringLut)
        {
            multiScatteredLuminance0 = AgesSkyMultipleScattering(P, light0ZenithCosAngle);
#if AGES_SKY_SECOND_LIGHT
            multiScatteredLuminance1 = AgesSkyMultipleScattering(P, light1ZenithCosAngle);
#endif
        }

        // Planet shadow.
        float tPlanet0 = AgesSkyRaySphereIntersectNearest(P, ray.light0Dir, planetO + AGES_SKY_PLANET_RADIUS_OFFSET * upVector, bottomRadius);
        float planetShadow0 = tPlanet0 >= 0.0 ? 0.0 : 1.0;
        float3 shadowP = P;
        if (ray.viewPass)
        {
            if (ray.skyViewFrame)
                shadowP = AgesSkyCameraPlanetPosKm() + t * AgesSkySkyViewLocalToWorld(worldDir);
            planetShadow0 *= AgesSkySampleShadow(shadowP, 0);
#if AGES_SKY_SAMPLE_CLOUD_SKY_AO
            multiScatteredLuminance0 *= ages_sky_sample_cloud_sky_ao(AgesSkyPlanetKmToCR(shadowP));
#endif
        }

        // Multiple scattering is diffuse light: neither shadowed nor attenuated
        // towards the light.
        float3 S = exposedLight0Illuminance * (planetShadow0 * transmittanceToLight0 * phaseTimesScattering0
                                               + multiScatteredLuminance0 * medium.scattering);
#if AGES_SKY_SECOND_LIGHT
        float tPlanet1 = AgesSkyRaySphereIntersectNearest(P, ray.light1Dir, planetO + AGES_SKY_PLANET_RADIUS_OFFSET * upVector, bottomRadius);
        float planetShadow1 = tPlanet1 >= 0.0 ? 0.0 : 1.0;
        if (ray.viewPass)
            planetShadow1 *= AgesSkySampleShadow(shadowP, 1);
        S += exposedLight1Illuminance * (planetShadow1 * transmittanceToLight1 * phaseTimesScattering1
                                         + multiScatteredLuminance1 * medium.scattering);
#endif

        // Contribution of a unit sphere of luminance with an isotropic phase,
        // used by the multi-scattering LUT.
        float3 safeExtinction = max(medium.extinction, 1.0e-9);
        result.multiScatAs1 += throughput * medium.scattering * dt;

        // Analytic integration over the segment (Frostbite, slide 28).
        float3 sInt = (S - S * sampleTransmittance) / safeExtinction;
        L += throughput * sInt;
        throughput *= sampleTransmittance;
    }

    if (ray.lighting && ray.ground && tMax == tBottom)
    {
        // Light bounced off the planet.
        float3 P = worldPos + tBottom * worldDir;
        float pHeight = length(P);
        float3 upVector = P / pHeight;
        float3 groundAlbedo = AgesSky.atmosphere.ground_albedo.rgb;

        float light0ZenithCosAngle = dot(ray.light0Dir, upVector);
        float3 transmittanceToLight0 = AgesSkyTransmittanceFromLut(pHeight, light0ZenithCosAngle);
        L += ray.light0Illuminance * transmittanceToLight0 * throughput * saturate(light0ZenithCosAngle) * groundAlbedo / AGES_SKY_PI;
#if AGES_SKY_SECOND_LIGHT
        float light1ZenithCosAngle = dot(ray.light1Dir, upVector);
        float3 transmittanceToLight1 = AgesSkyTransmittanceFromLut(pHeight, light1ZenithCosAngle);
        L += ray.light1Illuminance * transmittanceToLight1 * throughput * saturate(light1ZenithCosAngle) * groundAlbedo / AGES_SKY_PI;
#endif
    }

    result.L = L;
    result.opticalDepth = opticalDepth;
    result.transmittance = throughput;
    return;
}

AgesSkyScatteringResult AgesSkyIntegrateScatteredLuminance(AgesSkyRay ray)
{
    AgesSkyScatteringResult result = (AgesSkyScatteringResult)0;
    AgesSkyIntegrateScatteredLuminanceBody(ray, result);
    return result;
}


#endif
