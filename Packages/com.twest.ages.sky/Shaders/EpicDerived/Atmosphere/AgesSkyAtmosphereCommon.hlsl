// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/SkyAtmosphereCommon.ush
//           Engine/Shaders/Private/SkyAtmosphere.usf (RaySphereIntersectNearest, MoveToTopAtmosphere,
//             UvToSkyViewLutParams)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: resources and constants come from the engine-neutral bindings; lengths
// stay kilometres and are converted with the constants' world_to_km; our own
// acos/atan2; the 360-degree aerial perspective of capture views uses a basis
// built from the up axis instead of the world axes.

#ifndef AGES_SKY_ATMOSPHERE_COMMON_HLSL
#define AGES_SKY_ATMOSPHERE_COMMON_HLSL

#include "AgesSkyParticipatingMedia.hlsl"

// Offset in km that keeps ray starts clear of the ground. Must match the CPU side.
#define AGES_SKY_PLANET_RADIUS_OFFSET 0.001
// (top radius + 10 m) / top radius, for Earth.
#define AGES_SKY_PLANET_RADIUS_RATIO_SAFE_EDGE 1.00000155763

float AgesSkyBottomRadiusKm() { return AgesSky.atmosphere.radii.x; }
float AgesSkyTopRadiusKm()    { return AgesSky.atmosphere.radii.y; }

// ---- LUT addressing --------------------------------------------------------------

float2 AgesSkyFromUnitToSubUvs(float2 uv, float4 sizeAndInvSize)
{
    return (uv + 0.5 * sizeAndInvSize.zw) * (sizeAndInvSize.xy / (sizeAndInvSize.xy + 1.0));
}

float2 AgesSkyFromSubUvsToUnit(float2 uv, float4 sizeAndInvSize)
{
    return (uv - 0.5 * sizeAndInvSize.zw) * (sizeAndInvSize.xy / (sizeAndInvSize.xy - 1.0));
}

// Transmittance LUT parameterisation (Bruneton).
void AgesSkyTransmittanceUvToParams(float2 uv, out float viewHeight, out float viewZenithCosAngle)
{
    float bottomRadius = AgesSkyBottomRadiusKm();
    float topRadius = AgesSkyTopRadiusKm();
    float xmu = uv.x;
    float xr = uv.y;

    float h = sqrt(topRadius * topRadius - bottomRadius * bottomRadius);
    float rho = h * xr;
    viewHeight = sqrt(rho * rho + bottomRadius * bottomRadius);

    float dMin = topRadius - viewHeight;
    float dMax = rho + h;
    float d = dMin + xmu * (dMax - dMin);
    viewZenithCosAngle = d == 0.0 ? 1.0 : (h * h - rho * rho - d * d) / (2.0 * viewHeight * d);
    viewZenithCosAngle = clamp(viewZenithCosAngle, -1.0, 1.0);
}

float2 AgesSkyTransmittanceParamsToUv(float viewHeight, float viewZenithCosAngle)
{
    float bottomRadius = AgesSkyBottomRadiusKm();
    float topRadius = AgesSkyTopRadiusKm();
    float h = sqrt(max(0.0, topRadius * topRadius - bottomRadius * bottomRadius));
    float rho = sqrt(max(0.0, viewHeight * viewHeight - bottomRadius * bottomRadius));

    float discriminant = viewHeight * viewHeight * (viewZenithCosAngle * viewZenithCosAngle - 1.0) + topRadius * topRadius;
    float d = max(0.0, -viewHeight * viewZenithCosAngle + sqrt(discriminant)); // distance to the atmosphere boundary

    float dMin = topRadius - viewHeight;
    float dMax = rho + h;
    return float2((d - dMin) / (dMax - dMin), rho / h);
}

// Sky-view LUT: a latitude/longitude map around the camera, denser near the
// horizon. viewDirLocal is in the LUT's referential, whose third axis is up.
float2 AgesSkyViewLutParamsToUv(bool intersectGround, float viewZenithCosAngle, float3 viewDirLocal, float viewHeight)
{
    float bottomRadius = AgesSkyBottomRadiusKm();
    float vHorizon = sqrt(viewHeight * viewHeight - bottomRadius * bottomRadius);
    float cosBeta = vHorizon / viewHeight; // ground to horizon
    float beta = AgesSkyAcosFast(cosBeta);
    float zenithHorizonAngle = AGES_SKY_PI - beta;
    float viewZenithAngle = AgesSkyAcosFast(viewZenithCosAngle);

    float2 uv;
    if (!intersectGround)
    {
        float coord = viewZenithAngle / zenithHorizonAngle;
        coord = 1.0 - coord;
        coord = sqrt(coord);
        coord = 1.0 - coord;
        uv.y = coord * 0.5;
    }
    else
    {
        float coord = (viewZenithAngle - zenithHorizonAngle) / beta;
        coord = sqrt(coord);
        uv.y = coord * 0.5 + 0.5;
    }

    uv.x = (AgesSkyAtan2Fast(-viewDirLocal.y, -viewDirLocal.x) + AGES_SKY_PI) / (2.0 * AGES_SKY_PI);

    // Keep inside the valid sub-texel range.
    return AgesSkyFromUnitToSubUvs(uv, AgesSky.atmosphere.sky_view_lut_size);
}

float3 AgesSkyViewLutUvToDirection(float viewHeight, float2 uv)
{
    float bottomRadius = AgesSkyBottomRadiusKm();
    uv = AgesSkyFromSubUvsToUnit(uv, AgesSky.atmosphere.sky_view_lut_size);

    float vHorizon = sqrt(viewHeight * viewHeight - bottomRadius * bottomRadius);
    float cosBeta = vHorizon / viewHeight;
    float beta = AgesSkyAcosFast(cosBeta);
    float zenithHorizonAngle = AGES_SKY_PI - beta;

    float viewZenithAngle;
    if (uv.y < 0.5)
    {
        float coord = 2.0 * uv.y;
        coord = 1.0 - coord;
        coord *= coord;
        coord = 1.0 - coord;
        viewZenithAngle = zenithHorizonAngle * coord;
    }
    else
    {
        float coord = uv.y * 2.0 - 1.0;
        coord *= coord;
        viewZenithAngle = zenithHorizonAngle + beta * coord;
    }
    float cosViewZenithAngle = cos(viewZenithAngle);
    float sinViewZenithAngle = sqrt(1.0 - cosViewZenithAngle * cosViewZenithAngle) * (viewZenithAngle > 0.0 ? 1.0 : -1.0);

    float longitude = uv.x * 2.0 * AGES_SKY_PI;
    float cosLongitude = cos(longitude);
    float sinLongitude = sqrt(1.0 - cosLongitude * cosLongitude) * (longitude <= AGES_SKY_PI ? 1.0 : -1.0);
    return float3(sinViewZenithAngle * cosLongitude, sinViewZenithAngle * sinLongitude, cosViewZenithAngle);
}

// World direction -> sky-view LUT referential (rows forward, left, up).
float3 AgesSkyWorldToSkyViewLocal(float3 direction)
{
    return mul((float3x3)AgesSky.view.sky_view_lut_referential, direction);
}

float3 AgesSkySkyViewLocalToWorld(float3 direction)
{
    return mul(direction, (float3x3)AgesSky.view.sky_view_lut_referential);
}

// An orthonormal basis around the up axis for 360-degree maps (Duff et al. 2017).
void AgesSkyUpBasis(out float3 axisX, out float3 axisY, out float3 axisUp)
{
    float3 n = AgesSkyUp();
    float s = n.z >= 0.0 ? 1.0 : -1.0; // AGES-AXIS-OK: basis construction, symmetric in any up axis
    float a = -1.0 / (s + n.z); // AGES-AXIS-OK: basis construction, symmetric in any up axis
    float b = n.x * n.y * a;
    axisX = float3(1.0 + s * n.x * n.x * a, s * b, -s * n.x);
    axisY = float3(b, s + n.y * n.y * a, -n.y);
    axisUp = n;
}

// ---- transmittance --------------------------------------------------------------

// Square-root encoding keeps precision near the horizon in 8-bit LUTs.
float3 AgesSkyEncodeTransmittance(float3 transmittance) { return sqrt(transmittance); }
float3 AgesSkyDecodeTransmittance(float3 encoded)       { return encoded * encoded; }

// From the LUT; does not include the planet's shadow.
float3 AgesSkyTransmittanceFromLut(float viewHeight, float lightZenithCosAngle)
{
    float2 uv = AgesSkyTransmittanceParamsToUv(viewHeight, lightZenithCosAngle);
    return AgesSkyDecodeTransmittance(AGES_SKY_SAMPLE_LEVEL(AgesSkyTransmittanceLut, AgesSkyLinearClampSampler, uv, 0.0).rgb);
}

// Transmittance from a point (km, relative to the planet centre) towards a
// direction, zero when the planet is in the way.
// Returns through ages_result so the function has one return.
void AgesSkyAtmosphereTransmittanceBody(float3 planetCenterToPos, float3 direction, inout float3 ages_result)
{
    float2 sol = AgesSkyRayIntersectSphere(planetCenterToPos, direction, float4(0.0, 0.0, 0.0, AgesSkyBottomRadiusKm()));
    if (sol.x > 0.0 || sol.y > 0.0)
        { ages_result = 0.0; return; }

    float height = length(planetCenterToPos);
    float lightZenithCosAngle = dot(direction, planetCenterToPos / height);
    { ages_result = AgesSkyTransmittanceFromLut(height, lightZenithCosAngle); return; }
}

float3 AgesSkyAtmosphereTransmittance(float3 planetCenterToPos, float3 direction)
{
    float3 ages_result = (float3)0;
    AgesSkyAtmosphereTransmittanceBody(planetCenterToPos, direction, ages_result);
    return ages_result;
}

// Luminance of the disc of atmosphere light `i` seen along `direction`.
// Returns through ages_result so the function has one return.
void AgesSkyLightDiskLuminanceBody(float3 planetCenterToPos, float3 direction, uint i, inout float3 ages_result)
{
    float viewDotLight = dot(direction, AgesSky.lights.direction[i].xyz);
    float cosHalfApex = AgesSky.lights.direction[i].w;
    if (viewDotLight > cosHalfApex)
    {
        float3 transmittance = AgesSkyAtmosphereTransmittance(planetCenterToPos, direction);
        // Soften the outer part of the disc to avoid bloom flicker.
        float softEdge = saturate(2.0 * (viewDotLight - cosHalfApex) / (1.0 - cosHalfApex));
        { ages_result = transmittance * AgesSky.lights.disc_luminance[i].rgb * softEdge; return; }
    }
    { ages_result = 0.0; return; }
}

float3 AgesSkyLightDiskLuminance(float3 planetCenterToPos, float3 direction, uint i)
{
    float3 ages_result = (float3)0;
    AgesSkyLightDiskLuminanceBody(planetCenterToPos, direction, i, ages_result);
    return ages_result;
}

// ---- participating medium ----------------------------------------------------------

struct AgesSkyMediumSample
{
    float3 scattering;
    float3 absorption;
    float3 extinction;

    float3 scatteringMie;
    float3 absorptionMie;
    float3 extinctionMie;

    float3 scatteringRay;
    float3 absorptionRay;
    float3 extinctionRay;

    float3 scatteringOzo;
    float3 absorptionOzo;
    float3 extinctionOzo;

    float3 albedo;
};

// worldPos in km relative to the planet centre. Keep in step with the CPU
// transmittance integration.
AgesSkyMediumSample AgesSkySampleAtmosphereMedium(float3 worldPos)
{
    float sampleHeight = max(0.0, length(worldPos) - AgesSkyBottomRadiusKm());

    float densityMie = exp(AgesSky.atmosphere.mie_scattering.w * sampleHeight);
    float densityRay = exp(AgesSky.atmosphere.rayleigh.w * sampleHeight);

    float4 ozone = AgesSky.atmosphere.absorption_density; // x,y: lower layer constant, linear; z,w: upper
    float densityOzo = sampleHeight < AgesSky.atmosphere.absorption.w
        ? saturate(ozone.y * sampleHeight + ozone.x)
        : saturate(ozone.w * sampleHeight + ozone.z); // AGES-AXIS-OK: packed constant, not a vector

    AgesSkyMediumSample s;

    s.scatteringMie = densityMie * AgesSky.atmosphere.mie_scattering.rgb;
    s.absorptionMie = densityMie * AgesSky.atmosphere.mie_absorption.rgb;
    s.extinctionMie = densityMie * AgesSky.atmosphere.mie_extinction.rgb;

    s.scatteringRay = densityRay * AgesSky.atmosphere.rayleigh.rgb;
    s.absorptionRay = 0.0;
    s.extinctionRay = s.scatteringRay + s.absorptionRay;

    s.scatteringOzo = 0.0;
    s.absorptionOzo = densityOzo * AgesSky.atmosphere.absorption.rgb;
    s.extinctionOzo = s.scatteringOzo + s.absorptionOzo;

    s.scattering = s.scatteringMie + s.scatteringRay + s.scatteringOzo;
    s.absorption = s.absorptionMie + s.absorptionRay + s.absorptionOzo;
    s.extinction = s.extinctionMie + s.extinctionRay + s.extinctionOzo;
    s.albedo = s.scattering / max(0.001, s.extinction);
    return s;
}

// ---- ray helpers ----------------------------------------------------------------------

// Distance to the nearest sphere hit in front of the ray, -1 if none.
float AgesSkyRaySphereIntersectNearest(float3 rayOrigin, float3 rayDir, float3 sphereCenter, float sphereRadius)
{
    float2 sol = AgesSkyRayIntersectSphere(rayOrigin, rayDir, float4(sphereCenter, sphereRadius));
    float sol0 = sol.x;
    float sol1 = sol.y;
    float nearest = -1.0;
    if (sol0 < 0.0 && sol1 < 0.0)
        nearest = -1.0;
    else if (sol0 < 0.0)
        nearest = max(0.0, sol1);
    else if (sol1 < 0.0)
        nearest = max(0.0, sol0);
    else
        nearest = max(0.0, min(sol0, sol1));
    return nearest;
}

// Move a ray that starts in space to the top of the atmosphere. False if it
// misses the atmosphere.
bool AgesSkyMoveToTopAtmosphere(inout float3 worldPos, float3 worldDir)
{
    float viewHeight = length(worldPos);
    float topRadius = AgesSkyTopRadiusKm();
    bool hit = true;
    if (viewHeight > topRadius)
    {
        float tTop = AgesSkyRaySphereIntersectNearest(worldPos, worldDir, float3(0.0, 0.0, 0.0), topRadius);
        if (tTop < 0.0)
        {
            hit = false;
        }
        else
        {
            float3 upVector = worldPos / viewHeight;
            worldPos = worldPos + worldDir * tTop + upVector * -AGES_SKY_PLANET_RADIUS_OFFSET;
        }
    }
    return hit;
}

// The camera used by the sky math (never below the ground), km from the planet centre.
float3 AgesSkyCameraPlanetPosKm() { return AgesSky.atmosphere.sky_camera.xyz; }

// Camera-relative host position of a point given in km from the planet centre.
float3 AgesSkyPlanetKmToCR(float3 posKm)
{
    return (posKm + AgesSky.atmosphere.planet.xyz) * AgesSkyKmToWorld();
}

float3 AgesSkyCRToPlanetKm(float3 positionCR)
{
    return positionCR * AgesSkyWorldToKm() - AgesSky.atmosphere.planet.xyz;
}

float3 AgesSkyDistantSkyLightLuminance()
{
    return AgesSkyDistantSkyLight[0].rgb;
}

// ---- aerial perspective volume ------------------------------------------------------

// rgb: pre-exposed in-scattered luminance, a: transmittance. viewportUv addresses
// the volume of a camera view; relativeKm is the position relative to the sky
// camera. Capture views index the volume by direction instead.
float4 AgesSkyAerialPerspectiveFromVolume(float2 viewportUv, float3 relativeKm, float startDepthKm, float nearFadeOutRangeInvKm)
{
    float2 screenUv = viewportUv;
    float tDepth = max(0.0, length(relativeKm) - startDepthKm);

    float linearSlice = tDepth * AgesSky.atmosphere.ap_volume_depth.w;
    float linearW = linearSlice * AgesSky.atmosphere.ap_volume_depth.y;
    float nonLinW = sqrt(linearW); // squared distribution
    float nonLinSlice = nonLinW * AgesSky.atmosphere.ap_volume_depth.x;

    // Fade to nothing at depth 0, for luminance and opacity alike.
    const float halfSliceDepth = 0.70710678118654752; // sqrt(0.5)
    float weight = 1.0;
    if (nonLinSlice < halfSliceDepth)
        weight = saturate(nonLinSlice * nonLinSlice * 2.0);
    weight *= saturate(tDepth * nearFadeOutRangeInvKm);

    if (AgesSky.view.frame.w == AGES_SKY_VIEW_SKY_CAPTURE)
    {
        float3 axisX, axisY, axisUp;
        AgesSkyUpBasis(axisX, axisY, axisUp);
        float3 worldDir = normalize(relativeKm);
        float sinPhi = dot(worldDir, axisUp);
        float cosPhi = sqrt(max(1.0e-8, 1.0 - sinPhi * sinPhi));
        screenUv.y = sinPhi * 0.5 + 0.5;
        float cosTheta = dot(worldDir, axisX) / cosPhi;
        float sinTheta = dot(worldDir, axisY) / cosPhi;
        float theta = AgesSkyAcosFast(clamp(cosTheta, -1.0, 1.0));
        theta = sinTheta < 0.0 ? 2.0 * AGES_SKY_PI - theta : theta;
        screenUv.x = theta / (2.0 * AGES_SKY_PI);
        screenUv = AgesSkyFromUnitToSubUvs(screenUv, AgesSky.atmosphere.ap_volume_size);
    }

    float4 ap = AGES_SKY_SAMPLE_LEVEL(AgesSkyApVolume, AgesSkyLinearClampSampler, float3(screenUv, nonLinW), 0.0);

    // The volume holds transmittance, so fade both towards "no atmosphere".
    ap.rgb *= weight;
    ap.a = 1.0 - weight * (1.0 - ap.a);
    return ap;
}

float4 AgesSkyAerialPerspectiveFromVolume(float2 viewportUv, float3 positionCR)
{
    const float nearFadeOutRangeInvKm = 1.0 / 0.00001; // AGES-AXIS-OK: a 1 cm fade region expressed in km
    float3 relativeKm = AgesSkyCRToPlanetKm(positionCR) - AgesSkyCameraPlanetPosKm();
    return AgesSkyAerialPerspectiveFromVolume(viewportUv, relativeKm, AgesSky.atmosphere.ap_misc.y, nearFadeOutRangeInvKm);
}

// Compose `fogToApplyOver` (rgb in-scatter, a transmittance) over aerial
// perspective, which is usually the thinner of the two.
float4 AgesSkyApplyFogOverAerialPerspective(float4 ap, float4 fogToApplyOver)
{
    return float4(fogToApplyOver.rgb + ap.rgb * fogToApplyOver.a, fogToApplyOver.a * ap.a);
}

#endif
