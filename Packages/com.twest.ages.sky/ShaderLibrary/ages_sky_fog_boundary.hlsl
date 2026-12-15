// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// World-anchored boundary fog (SkyFogBoundarySettings) and the cloud horizon fade
// (SkyHeightFogSettings.cloudHorizonFadeDeg). Both are AGES additions applied on top of
// the height fog; Runtime/SkyFogBoundary.cs evaluates the same boundary fog on the CPU,
// step for step, so keep the two in sync.
//
// Positions are camera-relative world space (Unity, Y up). The constants come from
// SkyFogBoundary.Pack, per camera:
//   AgesSkyFogBoundaryA  xyz box centre relative to the camera, w falloff (m)
//   AgesSkyFogBoundaryB  x half size X, y half size Z, z density (1/m), w height falloff (1/m, base 2)
//   AgesSkyFogBoundaryC  x fog base height relative to the camera, y smallest transmittance,
//                        z 1 when the boundary fog is on, w cloud horizon fade (radians, 0 = off)
//   AgesSkyFogBoundaryD  x horizon colour: 0 the height fog's in-scattering colour, 1 the atmosphere's
//                        horizon luminance in the ray's direction (from the sky-view LUT)
#ifndef AGES_SKY_FOG_BOUNDARY_HLSL
#define AGES_SKY_FOG_BOUNDARY_HLSL

float4 AgesSkyFogBoundaryA;
float4 AgesSkyFogBoundaryB;
float4 AgesSkyFogBoundaryC;
float4 AgesSkyFogBoundaryD;

#define AGES_SKY_FOG_BOUNDARY_RAMP_SAMPLES 8

// Where the ray t*P (t in [0, 1]) is within (hx, hz) of the box centre; empty when t.x >= t.y.
float2 AgesSkyFogBoundarySlab(float3 P, float hx, float hz)
{
    float2 t = float2(0.0, 1.0);
    float3 c = AgesSkyFogBoundaryA.xyz;
    if (abs(P.x) < 1e-6)
    {
        if (abs(c.x) > hx) t = float2(1.0, 0.0);
    }
    else
    {
        float a = (c.x - hx) / P.x, b = (c.x + hx) / P.x;
        t = float2(max(t.x, min(a, b)), min(t.y, max(a, b)));
    }
    if (abs(P.z) < 1e-6)
    {
        if (abs(c.z) > hz) t = float2(1.0, 0.0);
    }
    else
    {
        float a = (c.z - hz) / P.z, b = (c.z + hz) / P.z;
        t = float2(max(t.x, min(a, b)), min(t.y, max(a, b)));
    }
    return t;
}

// Fully dense part between t0 and t1 that does not cross the base height, exact.
float AgesSkyFogBoundaryDenseNoCrossing(float t0, float t1, float3 P, float rayLength)
{
    float span = (t1 - t0) * rayLength;
    float y0 = t0 * P.y - AgesSkyFogBoundaryC.x;
    float y1 = t1 * P.y - AgesSkyFogBoundaryC.x;
    if (0.5 * (y0 + y1) <= 0.0) return span; // below the base: full density
    float k = AgesSkyFogBoundaryB.w;
    float e = k * max(min(y0, y1), 0.0);
    if (e > 125.0) return 0.0;
    const float ln2 = 0.69314718;
    float x = k * abs(y1 - y0);
    float g = x < 1e-4 ? 1.0 - 0.5 * ln2 * x : (1.0 - exp2(-min(x, 125.0))) / (x * ln2);
    return span * exp2(-e) * g;
}

float AgesSkyFogBoundaryDense(float t0, float t1, float3 P, float rayLength)
{
    if (t1 <= t0) return 0.0;
    if (abs(P.y) > 1e-6)
    {
        float tc = AgesSkyFogBoundaryC.x / P.y;
        if (tc > t0 && tc < t1)
            return AgesSkyFogBoundaryDenseNoCrossing(t0, tc, P, rayLength) + AgesSkyFogBoundaryDenseNoCrossing(tc, t1, P, rayLength);
    }
    return AgesSkyFogBoundaryDenseNoCrossing(t0, t1, P, rayLength);
}

// The ramp outside the box, with midpoint samples.
float AgesSkyFogBoundaryRamp(float t0, float t1, float3 P, float rayLength)
{
    if (t1 <= t0) return 0.0;
    float dt = (t1 - t0) / AGES_SKY_FOG_BOUNDARY_RAMP_SAMPLES;
    float sum = 0.0;
    [unroll]
    for (int i = 0; i < AGES_SKY_FOG_BOUNDARY_RAMP_SAMPLES; ++i)
    {
        float3 p = P * (t0 + (i + 0.5) * dt);
        float outside = max(abs(p.x - AgesSkyFogBoundaryA.x) - AgesSkyFogBoundaryB.x, abs(p.z - AgesSkyFogBoundaryA.z) - AgesSkyFogBoundaryB.y);
        float ramp = saturate(outside / AgesSkyFogBoundaryA.w);
        float height = max(p.y - AgesSkyFogBoundaryC.x, 0.0);
        sum += ramp * exp2(-min(AgesSkyFogBoundaryB.w * height, 125.0));
    }
    return sum * dt * rayLength;
}

// Transmittance of the boundary fog between the camera and a camera-relative position.
float AgesSkyFogBoundaryTransmittance(float3 positionCR)
{
    if (AgesSkyFogBoundaryC.z < 0.5) return 1.0;
    float rayLength = length(positionCR);
    if (rayLength < 1e-4) return 1.0;
    float f = AgesSkyFogBoundaryA.w;
    float2 inner = AgesSkyFogBoundarySlab(positionCR, AgesSkyFogBoundaryB.x, AgesSkyFogBoundaryB.y);
    float2 outer = AgesSkyFogBoundarySlab(positionCR, AgesSkyFogBoundaryB.x + f, AgesSkyFogBoundaryB.y + f);
    float depth;
    if (outer.x >= outer.y)
        depth = AgesSkyFogBoundaryDense(0.0, 1.0, positionCR, rayLength);
    else
    {
        depth = AgesSkyFogBoundaryDense(0.0, outer.x, positionCR, rayLength) + AgesSkyFogBoundaryDense(outer.y, 1.0, positionCR, rayLength);
        if (inner.x >= inner.y)
            depth += AgesSkyFogBoundaryRamp(outer.x, outer.y, positionCR, rayLength);
        else
            depth += AgesSkyFogBoundaryRamp(outer.x, inner.x, positionCR, rayLength) +
                     AgesSkyFogBoundaryRamp(inner.y, outer.y, positionCR, rayLength);
    }
    return max(exp(-depth * AgesSkyFogBoundaryB.z), AgesSkyFogBoundaryC.y);
}

#ifdef AGES_SKY_HEIGHT_FOG_COMMON_HLSL
// Adds the boundary fog behind the height fog. `fog`: rgb in-scattered luminance (not
// pre-exposed), a transmittance. The boundary fog takes the height fog's in-scattering colour,
// blended toward the atmosphere's horizon luminance by AgesSkyFogBoundaryD.x, so where it is
// opaque at the horizon it has the colour of the sky just above it.
float3 AgesSkyFogBoundaryHorizonColor(float3 positionCR, float3 fallback)
{
    if (AgesSky.atmosphere.radii.w <= 0.0) return fallback; // AGES-AXIS-OK: packed atmosphere-on flag
    float3 up = AgesSkyUp();
    float3 horizontal = positionCR - up * dot(positionCR, up);
    float horizontalLength = length(horizontal);
    if (horizontalLength < 1e-3) return fallback;
    float3 worldPos = AgesSkyCameraPlanetPosKm();
    float viewHeight = length(worldPos);
    if (viewHeight >= AgesSkyTopRadiusKm() * AGES_SKY_PLANET_RADIUS_RATIO_SAFE_EDGE) return fallback;
    // A level ray, nudged a little above the horizon so it reads the sky, not the ground below it.
    float3 direction = normalize(horizontal / horizontalLength + up * 0.02);
    float3 local = AgesSkyWorldToSkyViewLocal(direction);
    float3 localPos = float3(0.0, 0.0, viewHeight);
    bool intersectGround = AgesSkyRaySphereIntersectNearest(localPos, local, float3(0.0, 0.0, 0.0), AgesSkyBottomRadiusKm()) >= 0.0;
    float2 lutUv = AgesSkyViewLutParamsToUv(intersectGround, local.z, local, viewHeight); // AGES-AXIS-OK: LUT referential, third axis is up
    float3 luminance = AGES_SKY_SAMPLE_LEVEL(AgesSkyViewLut, AgesSkyLinearClampSampler, lutUv, 0.0).rgb; // pre-exposed
    return luminance * AgesSky.atmosphere.sky_luminance_factor.rgb * AgesSkyOneOverPreExposure();
}

float4 AgesSkyApplyFogBoundary(float4 fog, float3 positionCR)
{
    if (AgesSkyFogBoundaryC.z < 0.5) return fog;
    float t = AgesSkyFogBoundaryTransmittance(positionCR);
    if (t >= 1.0) return fog;
    float3 color = AgesSkyFogInscatteringColor(positionCR, length(positionCR));
    if (AgesSkyFogBoundaryD.x > 0.0)
        color = lerp(color, AgesSkyFogBoundaryHorizonColor(positionCR, color), AgesSkyFogBoundaryD.x);
    return float4(fog.rgb + fog.a * (1.0 - t) * color, fog.a * t);
}
#endif

// How much of a cloud at `positionCR` takes the fog of a level ray instead of its own
// (1 at the horizon, 0 from cloudHorizonFadeDeg up), and that level ray's end point:
// same distance, at the camera's height. Lets distant clouds fade into the ground fog.
float AgesSkyCloudHorizonWeight(float3 positionCR, float3 up, out float3 levelCR)
{
    levelCR = positionCR;
    float fade = AgesSkyFogBoundaryC.w;
    if (fade <= 0.0) return 0.0;
    float rayLength = length(positionCR);
    if (rayLength < 1e-3) return 0.0;
    float sinElevation = dot(positionCR, up) / rayLength;
    float elevation = asin(clamp(sinElevation, -1.0, 1.0));
    float3 horizontal = positionCR - up * dot(positionCR, up);
    float horizontalLength = length(horizontal);
    if (horizontalLength < 1e-3) return 0.0;
    levelCR = horizontal * (rayLength / horizontalLength);
    return saturate(1.0 - elevation / fade);
}

// Fog over a cloud. `cloud`: rgb luminance, a transmittance; `fog`: rgb in-scattering in
// the same units, a transmittance. Away from the horizon the fog paints its colour over the
// cloud as usual. Near it (horizon weight from AgesSkyCloudHorizonWeight) the part of the
// cloud the fog hides fades into whatever is behind it instead: the sky behind a far cloud
// is fogged on its own, at its own depth, so painting the fog colour on the cloud as well
// left the cloud a different colour from the sky around it, and every gap in a far cloud
// showed as a speck of that sky. Runtime/SkyCloudHorizon.cs mirrors this for the tests.
float4 AgesSkyCloudFogOver(float4 cloud, float4 fog, float horizon)
{
    float coverage = saturate(1.0 - cloud.a);
    float3 painted = cloud.rgb * fog.a + coverage * fog.rgb;
    float keep = 1.0 - horizon * (1.0 - fog.a); // the share of the cloud's opacity still seen
    return float4(lerp(painted, cloud.rgb * fog.a, horizon), 1.0 - coverage * keep);
}

#endif
