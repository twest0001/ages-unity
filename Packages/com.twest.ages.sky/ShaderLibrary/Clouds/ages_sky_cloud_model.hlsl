// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The AGES cloud density model: a coverage map shaped by a height profile,
// carved out of tiling 3D noise and eroded by finer noise. Written from scratch;
// the general layering follows the published idea in Schneider, "The Real-Time
// Volumetric Cloudscapes of Horizon Zero Dawn" (SIGGRAPH 2015).
//
// To replace it, define AGES_SKY_CLOUD_MODEL and provide AgesSkyCloudSample()
// with the signature below before including a cloud kernel file. Your function
// must report conservativeDensity > 0 everywhere its extinction can be > 0:
// the ray march skips the rest.
#ifndef AGES_SKY_CLOUD_MODEL_HLSL
#define AGES_SKY_CLOUD_MODEL_HLSL

#include "../ages_sky_common.hlsl"
#include "ages_sky_cloud_bindings.hlsl"

struct AgesSkyCloudModelParams
{
    float coverage;          // 0..1, scales the coverage map
    float densityPerMeter;   // extinction at full density
    float shapeTiles;        // noise repetitions per host unit
    float detailTiles;
    float coverageTiles;
    float erosion;           // 0..1
    float bottomSoftness;    // in layer heights
    float topSoftness;
    float anvilBias;         // 0..1, widens the tops
    float3 windOffset;       // accumulated wind, host units
    float3 albedo;
    float3 emissive;         // luminance per metre
    float phaseG;
    float phaseG2;
    float phaseBlend;
    float msScattering;
    float msExtinction;
    float msPhase;
};

// What the lighting reads at one point.
struct AgesSkyCloudMedium
{
    float3 extinction;          // 1/m
    float3 albedo;
    float3 emissive;            // luminance per metre
    float ambientOcclusion;     // used when AGES_SKY_CLOUD_OVERRIDE_AO is 1
    float phaseG;               // used when AGES_SKY_CLOUD_PER_SAMPLE_PHASE is 1
    float phaseG2;
    float phaseBlend;
    float conservativeDensity;  // 0 = certainly empty
};

// Local lowering (component AgesCloudLowering; all zero = off, the model is unchanged): a rotating wall cloud
// that hangs below the layer around one point, drawn by this same model so it shares the layer's lighting,
// shadows and wind.
//   A: xyz centre (host units), w strength 0..1 (0 = off)
//   B: x radius (host units), y lowered base altitude (km), z extended layer bottom (km), w extended layer thickness (km)
//   C: x rotation phase (rad), y twist (rad, extra turn at the core), z inflow pull 0..1, w nominal layer base altitude (km)
//   D: x nominal layer thickness (km), y glow (emissive luminance per metre at full lowering)
float4 AgesSkyCloudLocalA;
float4 AgesSkyCloudLocalB;
float4 AgesSkyCloudLocalC;
float4 AgesSkyCloudLocalD;

AgesSkyCloudModelParams AgesSkyCloudParams()
{
    float worldToMeters = AgesSkyWorldToMeters();

    AgesSkyCloudModelParams p;
    p.coverage = AgesSky.clouds.model_shape.x;
    p.densityPerMeter = AgesSky.clouds.model_shape.y / worldToMeters;
    p.shapeTiles = AgesSky.clouds.model_shape.z;
    p.detailTiles = AgesSky.clouds.model_shape.w;
    p.coverageTiles = AgesSky.clouds.model_wind_offset.w;
    p.erosion = AgesSky.clouds.model_profile.x;
    p.bottomSoftness = AgesSky.clouds.model_profile.y;
    p.topSoftness = AgesSky.clouds.model_profile.z;
    p.anvilBias = AgesSky.clouds.model_profile.w;
    p.windOffset = AgesSky.clouds.model_wind_offset.xyz;
    p.albedo = AgesSky.clouds.model_albedo.rgb;
    p.emissive = AgesSky.clouds.model_emissive.rgb;
    p.phaseG = AgesSky.clouds.model_phase.x;
    p.phaseG2 = AgesSky.clouds.model_phase.y;
    p.phaseBlend = AgesSky.clouds.model_albedo.w;
    p.msScattering = AgesSky.clouds.model_phase.z;
    p.msExtinction = AgesSky.clouds.model_phase.w;
    p.msPhase = AgesSky.clouds.model_emissive.w;
    return p;
}

// Two axes spanning the plane across the up axis.
void AgesSkyCloudGroundAxes(out float3 axisA, out float3 axisB)
{
    float3 up = AgesSkyUp();
    float3 reference = abs(up.x) < 0.9 ? float3(1.0, 0.0, 0.0) : float3(0.0, 1.0, 0.0);
    axisA = normalize(cross(reference, up));
    axisB = cross(up, axisA);
}

float AgesSkyCloudRemap(float v, float low, float high)
{
    return saturate((v - low) / max(high - low, 1.0e-5));
}

#ifndef AGES_SKY_CLOUD_MODEL
// positionCR: camera-relative host position. heightFraction: 0 at the bottom of
// the cloud layer, 1 at the top.
// Single-return wrapper: the body below returns early through the out parameter.
void AgesSkyCloudSampleBody(float3 positionCR, float heightFraction, AgesSkyCloudModelParams params, inout AgesSkyCloudMedium medium)
{
    medium.extinction = 0.0;
    medium.albedo = params.albedo;
    medium.emissive = 0.0;
    medium.ambientOcclusion = saturate(0.2 + 0.8 * heightFraction);
    medium.phaseG = params.phaseG;
    medium.phaseG2 = params.phaseG2;
    medium.phaseBlend = params.phaseBlend;
    medium.conservativeDensity = 0.0;

    // The noise drifts with the wind.
    float3 samplePos = positionCR + AgesSkyCameraPosition() - params.windOffset;

    float3 axisA, axisB;
    AgesSkyCloudGroundAxes(axisA, axisB);

    // Local lowering: lower the base around the centre, fill it with cloud, and turn the noise about the axis.
    float localW = 0.0;
    if (AgesSkyCloudLocalA.w > 0.0)
    {
        float kmToWorld = AgesSkyKmToWorld();
        float3 d = positionCR + AgesSkyCameraPosition() - AgesSkyCloudLocalA.xyz;
        float2 dg = float2(dot(d, axisA), dot(d, axisB));
        float r = length(dg);
        float R = max(AgesSkyCloudLocalB.x, 1.0);
        float u = saturate(r / R);
        float edge = 1.0 - smoothstep(0.48, 1.0, u);
        localW = AgesSkyCloudLocalA.w * edge;
        float alt = AgesSkyCloudLocalB.z + heightFraction * AgesSkyCloudLocalB.w;     // km
        float nomBase = AgesSkyCloudLocalC.w, nomTop = nomBase + AgesSkyCloudLocalD.x;
        float baseL = nomBase;
        if (localW > 0.0)
        {
            // Rotate the layer's own noise. Blend displacement rather than phase so the
            // outer annulus does not wind into ever tighter rings as the storm ages.
            float ang = AgesSkyCloudLocalC.x + AgesSkyCloudLocalC.y * (1.0 - u) * (1.0 - u);
            float sn, cs;
            sincos(ang, sn, cs);
            float2 dr = float2(dg.x * cs - dg.y * sn, dg.x * sn + dg.y * cs) * (1.0 + AgesSkyCloudLocalC.z * edge);
            samplePos += (axisA * (dr.x - dg.x) + axisB * (dr.y - dg.y)) * localW;

            // The low skirt rises with horizontal distance, independent of the height
            // of the parent deck. A tall deck otherwise produces a vertical cylinder.
            float drop = max(0.0, nomBase - AgesSkyCloudLocalB.y);
            float radiusKm = R / kmToWorld;
            float rise = radiusKm * (0.32 * u + 0.58 * u * u);
            float billow = AGES_SKY_SAMPLE_LEVEL(AgesSkyCloudShapeNoise, AgesSkyLinearRepeatSampler,
                                                 samplePos / R * 0.7, 0.0).r;
            rise += radiusKm * (billow - 0.5) * 0.22 * smoothstep(0.0, 0.24, u);
            baseL -= localW * (drop - clamp(rise, 0.0, drop));
            params.bottomSoftness = lerp(params.bottomSoftness, min(params.bottomSoftness, 0.03 / max(nomTop - baseL, 1.0e-4)), localW);
        }
        heightFraction = (alt - baseL) / max(nomTop - baseL, 1.0e-4);
        if (heightFraction <= 0.0 || heightFraction >= 1.0)
            return;
    }
    medium.ambientOcclusion = saturate(0.2 + 0.8 * heightFraction);

    float2 coverageUv = float2(dot(samplePos, axisA), dot(samplePos, axisB)) * params.coverageTiles;
    float coverageTexel =
        AGES_SKY_SAMPLE_LEVEL(AgesSkyCloudCoverageMap, AgesSkyLinearRepeatSampler, coverageUv, 0.0).r;
    // A second, larger octave turned by 33 degrees: the first map repeats every 1/coverageTiles km, and at a grazing
    // angle dozens of copies are in view as an obvious pattern. The two octaves share no common period.
    float2 coverageUvB = float2(coverageUv.x * 0.8387 - coverageUv.y * 0.5446, coverageUv.x * 0.5446 + coverageUv.y * 0.8387) * 0.37 + 0.31;
    float coverageTexelB =
        AGES_SKY_SAMPLE_LEVEL(AgesSkyCloudCoverageMap, AgesSkyLinearRepeatSampler, coverageUvB, 0.0).r;
    // Blend, then restore the contrast the blend loses.
    float coverageMix = lerp(coverageTexel, coverageTexelB, 0.4);
    coverageTexel = saturate((coverageMix - 0.5) * 1.25 + 0.5);
    // The same two texels bend the shape and detail lookups by a fraction of a tile, so the small cloud cells do not
    // sit on a regular lattice either. It costs no extra texture fetch.
    float3 warp = float3(coverageTexel - 0.5, 0.5 - coverageTexelB, (coverageTexel - coverageTexelB) * 0.5) * 0.5;

    float coverage = saturate(params.coverage * coverageTexel * 1.5);
    coverage = lerp(coverage, 1.0, saturate(localW * 1.2));   // the wall cloud is a solid mass
    // Anvils: raise the coverage near the top of the layer.
    float anvil = lerp(1.0, 0.5, params.anvilBias * AgesSkyCloudRemap(heightFraction, 0.6, 0.85));
    coverage = pow(max(coverage, 0.0), anvil);

    float profile = smoothstep(0.0, max(params.bottomSoftness, 1.0e-3), heightFraction) *
                    smoothstep(0.0, max(params.topSoftness, 1.0e-3), 1.0 - heightFraction);

    // The shape noise is at most 1, so nothing exists where this is 0.
    medium.conservativeDensity = saturate(profile - (1.0 - coverage));
    if (medium.conservativeDensity <= 0.0)
        return;

    float shape = AGES_SKY_SAMPLE_LEVEL(AgesSkyCloudShapeNoise, AgesSkyLinearRepeatSampler,
                                        samplePos * params.shapeTiles + warp, 0.0).r;
    float density = AgesSkyCloudRemap(shape * profile, 1.0 - coverage, 1.0);
    if (density <= 0.0)
        return;

    float detail = AGES_SKY_SAMPLE_LEVEL(AgesSkyCloudDetailNoise, AgesSkyLinearRepeatSampler,
                                         samplePos * params.detailTiles + warp * 2.0, 0.0).r;
    // Wisps near the base, billows higher up.
    float detailShape = lerp(detail, 1.0 - detail, saturate(heightFraction * 4.0));
    density = AgesSkyCloudRemap(density, params.erosion * detailShape, 1.0);

    medium.extinction = params.densityPerMeter * density;
    medium.emissive = density > 0.0 ? params.emissive + float3(0.55, 0.68, 0.64) * (AgesSkyCloudLocalD.y * localW * saturate(3.0 * density)) : float3(0.0, 0.0, 0.0);   // D.y: glow of the lowered cloud (lightning, the funnel's own light)
    return;
}

AgesSkyCloudMedium AgesSkyCloudSample(float3 positionCR, float heightFraction, AgesSkyCloudModelParams params)
{
    AgesSkyCloudMedium medium = (AgesSkyCloudMedium)0;
    AgesSkyCloudSampleBody(positionCR, heightFraction, params, medium);
    return medium;
}

#endif

#endif
