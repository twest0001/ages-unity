// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/MegaLights/MegaLightsSampling.usf, MegaLightsLightTargetPDF.ush,
//           Engine/Shaders/Private/LightCulling.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Kernel SampleLights, one thread per downsampled pixel: draw lights from the
// pixel's cell by importance, favouring lights that were visible last frame.
// The adapter defines AgesMLLoadSurface first.
#ifndef AGES_ML_SAMPLE_LIGHTS_HLSL
#define AGES_ML_SAMPLE_LIGHTS_HLSL

#include "../../../ShaderLibrary/ages_manylight_surface.hlsl"
#include "AgesMLSampleCommon.hlsl"
#include "AgesMLLightSampler.hlsl"
#include "AgesMLLightHash.hlsl"

StructuredBuffer<uint>  _AgesMLCells;
StructuredBuffer<uint>  _AgesMLPrevIndex;
StructuredBuffer<float> _AgesMLPowerRatio;
StructuredBuffer<uint>  _AgesMLVisibleHashPrev;
StructuredBuffer<uint>  _AgesMLHiddenHashPrev;
Texture2D<uint>  _AgesMLPackedPixel;
Texture2D<uint2> _AgesMLHistoryCoord;
Texture2D<uint>  _AgesMLTileMask;
RWTexture2D<uint> _AgesMLSamples;
RWTexture2D<uint> _AgesMLSampleRays;

uint AgesMLCellIndex(uint2 pixel, float viewDepth)
{
    uint2 xy = min(pixel / uint(AgesML_GridZ.x), AgesML_Grid.xy - 1u);
    float slice = floor(log2(max(viewDepth, 1e-6)) * AgesML_GridZ.y + AgesML_GridZ.z);
    uint z = uint(clamp(slice, 0.0, float(AgesML_Grid.z - 1u)));
    return (z * AgesML_Grid.y + xy.y) * AgesML_Grid.x + xy.x;
}

#define AGES_ML_ATTENUATION_FALLOFF 0.18

// The source's per-pixel energy cull: skips a light that could not matter even
// unshadowed, before the BRDF is evaluated.
bool AgesMLPassesEnergyCull(AgesMLSurface s, AgesMLLight light)
{
    float3 toLight = light.positionCr - s.positionCr;
    float d2 = max(dot(toLight, toLight), 1e-8);
    float mask = saturate(1.0 - pow(d2 * light.invRange * light.invRange, 2.0));
    float power = AgesMLLuminance(light.color) * max(light.diffuseScale, light.specularScale);
    float estimate = power * mask * mask / (d2 * 3.14159265359);
    return estimate * AgesML_Sampling.w >= AgesML_Sampling.x / AGES_ML_ATTENUATION_FALLOFF;
}

void AgesMLConsiderLight(AgesMLSurface s, uint lightIndex, uint visibleHash[AGES_ML_VISIBLE_WORDS],
                         bool guide, bool hasValidHistory, inout AgesMLLightSampler sampler_)
{
    AgesMLLight light = _AgesMLLights[lightIndex];
    if ((s.layerMask & (light.flags >> AGES_ML_LIGHT_LAYER_SHIFT)) == 0) return;
    if (!AgesMLPassesEnergyCull(s, light)) return;

    // Target function: perceptual weight of the unshadowed, pre-exposed luminance.
    float3 diffuse, specular;
    AgesMLEvaluateLight(s, light, diffuse, specular);
    float luminance = AgesMLLuminance(diffuse + specular) * AgesML_Sampling.w;
    float weight = log2(luminance * AgesMLSmoothFalloffMask(luminance, AgesML_Sampling.x) + 1.0);
    if (weight <= 0.0) return;

    bool wasVisible = true;
    uint prevIndex = _AgesMLPrevIndex[lightIndex];
    if (guide && prevIndex != 0xFFFFFFFFu)
    {
        wasVisible = AgesMLIsLightVisible(visibleHash, prevIndex);
        if (!wasVisible)
        {
            // A light that was only below the weight floor last frame was never
            // sampled; do not treat it as shadowed.
            wasVisible = luminance * _AgesMLPowerRatio[lightIndex] < AgesML_Sampling.x;
        }
    }
    if (!wasVisible)
    {
        weight *= hasValidHistory ? AgesML_Sampling.y : AgesML_Sampling.z;
    }
    AgesMLAddLightSample(sampler_, weight, lightIndex, wasVisible);
}

void AgesMLWriteEmptySamples(uint2 ds, uint count)
{
    for (uint i = 0; i < count; ++i)
    {
        uint2 coord = AgesMLSampleCoord(ds, i);
        _AgesMLSamples[coord] = AgesMLPackSample(AgesMLInitSample());
        _AgesMLSampleRays[coord] = AgesMLPackSampleRay(AgesMLInitSampleRay());
    }
}

[numthreads(8, 8, 1)]
void SampleLights(uint3 dispatchId : SV_DispatchThreadID)
{
    uint2 ds = dispatchId.xy;
    if (any(ds >= uint2(AgesML_DownsampledSize.xy))) return;

    uint count = AgesMLSamplesPerPixel();
    uint2 pixel = AgesMLDownsampledToPixel(ds);
    if ((_AgesMLTileMask[pixel / 8u] & 1u) == 0)
    {
        AgesMLWriteEmptySamples(ds, count);
        return;
    }
    AgesMLSurface s = AgesMLLoadSurface(pixel);
    if (!s.valid)
    {
        AgesMLWriteEmptySamples(ds, count);
        return;
    }

    uint frameIndex = AgesMLStateFrameIndex();
    bool guide = AgesMLHasFeature(AGES_ML_FEATURE_GUIDE_BY_HISTORY) && (AgesML_Counts.z & AGES_ML_HISTORY_VALID) != 0;
    bool hasValidHistory = false;
    float2 prevPixel = float2(pixel);
    if (guide)
    {
        hasValidHistory = (_AgesMLPackedPixel[pixel] & 0xFu) != 0;
        uint2 shift = firstbithigh(uint2(65535u, 65535u) / uint2(AgesML_ViewSize.xy));
        prevPixel = float2(_AgesMLHistoryCoord[pixel] >> shift);
    }

    // Stochastic offset approximates bilinear filtering of the per-tile history.
    prevPixel += (AgesMLNoiseVec2(ds, frameIndex) - 0.5) * float(AGES_ML_HASH_TILE_SIZE);
    int2 prevTile = clamp(int2(floor(prevPixel / float(AGES_ML_HASH_TILE_SIZE))), int2(0, 0), int2(AgesML_Hash.zw) - 1);
    uint prevTileIndex = uint(prevTile.y) * AgesML_Hash.z + uint(prevTile.x);

    uint visibleHash[AGES_ML_VISIBLE_WORDS];
    for (uint w = 0; w < AGES_ML_VISIBLE_WORDS; ++w)
    {
        visibleHash[w] = guide ? _AgesMLVisibleHashPrev[prevTileIndex * AGES_ML_VISIBLE_WORDS + w] : 0xFFFFFFFFu;
    }

    AgesMLLightSampler sampler_ = AgesMLInitLightSampler(AgesMLNoiseScalar(ds, frameIndex), count);

    uint cellBase = AgesMLCellIndex(pixel, s.viewDepth) * AgesML_Grid.w;
    uint lightsInCell = min(_AgesMLCells[cellBase], uint(AgesML_GridZ.w));
    [loop]
    for (uint i = 0; i < lightsInCell; ++i)
    {
        uint lightIndex = _AgesMLCells[cellBase + 1u + i];
        if (lightIndex >= AgesML_Counts.x) break;
        AgesMLConsiderLight(s, lightIndex, visibleHash, guide, hasValidHistory, sampler_);
    }

    for (uint k = 0; k < AGES_ML_MAX_SAMPLES; ++k)
    {
        if (k >= count) break;
        AgesMLCandidate candidate = AgesMLUnpackCandidate(sampler_.packedSamples[k]);

        AgesMLSample sample_ = AgesMLInitSample();
        sample_.visible = true;
        sample_.guidedAsVisible = guide ? candidate.wasVisible : true;
        sample_.lightIndex = candidate.lightIndex;
        sample_.weight = candidate.weight;

        AgesMLSampleRay ray = AgesMLInitSampleRay();
        uint2 coord = AgesMLSampleCoord(ds, k);

        if (sample_.lightIndex != AGES_ML_NO_LIGHT)
        {
            AgesMLLight light = _AgesMLLights[sample_.lightIndex];
            bool softSource = (light.flags & AGES_ML_LIGHT_SOFT) != 0 && AgesMLHasFeature(AGES_ML_FEATURE_SOFT_SHADOWS);
            if (softSource)
            {
                ray.uv = AgesMLNoiseVec2(coord, frameIndex);
            }

            // Penumbra: the light was seen last frame but some of its rays were blocked.
            bool penumbra = true;
            uint prevIndex = _AgesMLPrevIndex[sample_.lightIndex];
            if (guide && hasValidHistory && prevIndex != 0xFFFFFFFFu)
            {
                penumbra = candidate.wasVisible && AgesMLIsLightHidden(_AgesMLHiddenHashPrev, prevTileIndex, prevIndex);
            }

            ray.completed = (light.flags & AGES_ML_LIGHT_CAST_SHADOW) == 0;
            sample_.weight = sampler_.weightSum / max(sample_.weight, 1e-6);

            // The same light drawn twice needs one ray, unless it has a soft edge here.
            if (!(softSource && penumbra) && k + 1u < count)
            {
                AgesMLCandidate next = AgesMLUnpackCandidate(sampler_.packedSamples[min(k + 1u, AGES_ML_MAX_SAMPLES - 1u)]);
                if (next.lightIndex == candidate.lightIndex)
                {
                    sample_.weight = 0.0;
                    sample_.visible = false;
                    ray.completed = true;
                }
            }
        }

        _AgesMLSamples[coord] = AgesMLPackSample(sample_);
        _AgesMLSampleRays[coord] = AgesMLPackSampleRay(ray);
    }
}

#endif
