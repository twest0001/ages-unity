// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/MegaLights/MegaLightsDenoiserSpatial.usf
// Original: Engine/Shaders/Private/MonteCarlo.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Variance-guided spatial filter on the accumulated lighting. Entry point:
// AgesMLDenoiseSpatial. Writes filtered diffuse and specular; the composite
// pass (ours) modulates them by the surface and adds them to the colour target.
// Not ported: hair, subsurface checkerboard, front-layer translucency, debug.
//
// The adapter includes this after defining:
//   float3 AgesMLRelPosition(uint2 pixel, out float linearDepth)  camera-relative
//   float3 AgesMLSurfaceNormal(uint2 pixel)                       world, unit
//   float  AgesMLSurfaceRoughness(uint2 pixel)
//   uint2  AgesMLRandomSeed(uint2 cell, uint frame)               16-bit values
#ifndef AGES_ML_DENOISE_SPATIAL_HLSL
#define AGES_ML_DENOISE_SPATIAL_HLSL

#include "DenoiseCommon.hlsl"

Texture2D<uint> _AgesMLTileMask;
Texture2D<float3> _AgesMLDiffuse;
Texture2D<float3> _AgesMLSpecular;
Texture2D<float4> _AgesMLMoments;
Texture2D<uint> _AgesMLFrameCount;
Texture2D<float2> _AgesMLHistoryConfidence;
Texture2D<float> _AgesMLConfidence;
SamplerState sampler_AgesMLPointClamp;

RWTexture2D<float3> _AgesMLOutDiffuse;
RWTexture2D<float3> _AgesMLOutSpecular;

uint2 _AgesMLViewSize;
uint2 _AgesMLTileCount;
float _AgesMLMaxFramesAccumulated;
float _AgesMLSpatialDepthWeightScale;
float _AgesMLSpatialKernelRadius;
uint _AgesMLSpatialNumSamples;
float _AgesMLSpatialMaxDisocclusionFrames;
float _AgesMLSpatialDiffuseVarianceScale;
float _AgesMLSpatialSpecularVarianceScale;
float _AgesMLSpatialHistoryStdDevThreshold;
uint _AgesMLSpatialEnabled;

#define AGES_ML_BORDER 2
#define AGES_ML_SHARED_SIZE (AGES_ML_TILE_SIZE + 2 * AGES_ML_BORDER)
#ifndef AGES_ML_PI
#define AGES_ML_PI 3.14159265359
#endif

groupshared float4 gAgesMLSharedMoments[AGES_ML_SHARED_SIZE][AGES_ML_SHARED_SIZE];
groupshared float2 gAgesMLSharedHistoryConfidence[AGES_ML_SHARED_SIZE][AGES_ML_SHARED_SIZE];

float2 AgesMLHammersley(uint index, uint count, uint2 random)
{
    float e1 = frac((float)index / (float)count + (float)(random.x & 0xFFFFu) / 65536.0);
    float e2 = (float)((reversebits(index) >> 16) ^ (random.y & 0xFFFFu)) / 65536.0;
    return float2(e1, e2);
}

float2 AgesMLConcentricDisk(float2 e)
{
    float2 p = 2.0 * e - 0.99999994;
    float2 a = abs(p);
    float lo = min(a.x, a.y);
    float hi = max(a.x, a.y);
    float epsilon = 5.42101086243e-20; // avoids 0/0
    float phi = (AGES_ML_PI / 4.0) * (lo / (hi + epsilon) + 2.0 * (a.y >= a.x ? 1.0 : 0.0));
    const uint signMask = 0x80000000u;
    float2 disk = asfloat((asuint(float2(cos(phi), sin(phi))) & ~signMask) | (asuint(p) & signMask));
    return disk * hi;
}

float AgesMLSpecularLobeHalfAngle(float roughness)
{
    float energy = 0.75;
    return atan(roughness * roughness * energy / (1.0 - energy));
}

// Spread of the temporal confidence around a pixel: high where the history is
// likely noisy.
float2 AgesMLHistoryConfidenceStdDev(uint2 local)
{
    float2 sum = 0.0;
    float2 sqSum = 0.0;
    float count = 0.0;
    for (int y = -AGES_ML_BORDER; y <= AGES_ML_BORDER; ++y)
    {
        for (int x = -AGES_ML_BORDER; x <= AGES_ML_BORDER; ++x)
        {
            bool isCenter = x == 0 && y == 0;
            bool isCorner = abs(x) == AGES_ML_BORDER && abs(y) == AGES_ML_BORDER;
            if (isCenter || isCorner)
                continue;
            int2 c = int2(local) + AGES_ML_BORDER + int2(x, y);
            float2 s = gAgesMLSharedHistoryConfidence[c.y][c.x];
            sum += s;
            sqSum += s * s;
            count += 1.0;
        }
    }
    float2 mean = sum / count;
    return sqrt(max(sqSum / count - mean * mean, 0.0));
}

[numthreads(AGES_ML_TILE_SIZE, AGES_ML_TILE_SIZE, 1)]
void AgesMLDenoiseSpatial(uint3 groupId : SV_GroupID, uint3 threadId : SV_GroupThreadID, uint3 dispatchId : SV_DispatchThreadID)
{
    uint2 pixel = dispatchId.xy;
    bool inView = all(pixel < _AgesMLViewSize);
    if (any(groupId.xy >= _AgesMLTileCount))
        return;
    // This test reads a resource, so it must not return before the barrier.
    bool lit = (_AgesMLTileMask[groupId.xy] & AGES_ML_TILE_BIT_LIT) != 0u;

    // The whole group loads the neighbourhood; every thread takes part in the
    // barrier, so no early return before it.
    for (uint sy = threadId.y; sy < AGES_ML_SHARED_SIZE; sy += AGES_ML_TILE_SIZE)
    {
        for (uint sx = threadId.x; sx < AGES_ML_SHARED_SIZE; sx += AGES_ML_TILE_SIZE)
        {
            int2 coord = int2(groupId.xy * AGES_ML_TILE_SIZE) + int2(sx, sy) - AGES_ML_BORDER;
            // Moments repeat at the view border; confidence outside it reads
            // as fully confident.
            bool outside = any(coord < 0) || any(coord >= int2(_AgesMLViewSize));
            int2 clamped = clamp(coord, 0, int2(_AgesMLViewSize) - 1);
            gAgesMLSharedMoments[sy][sx] = _AgesMLMoments[clamped];
            gAgesMLSharedHistoryConfidence[sy][sx] = outside ? float2(1.0, 1.0) : _AgesMLHistoryConfidence[clamped];
        }
    }
    GroupMemoryBarrierWithGroupSync();

    if (!inView)
        return;
    if (!lit)
    {
        _AgesMLOutDiffuse[pixel] = 0.0;
        _AgesMLOutSpecular[pixel] = 0.0;
        return;
    }

    float numFrames = AgesMLUnpackNumFrames((float)_AgesMLFrameCount[pixel]);
    float3 centerDiffuse = _AgesMLDiffuse[pixel];
    float3 centerSpecular = _AgesMLSpecular[pixel];
    bool valid = _AgesMLSpatialEnabled != 0u ? numFrames > 0.0 : AgesMLIsLightingValid(centerDiffuse);
    if (!valid)
    {
        _AgesMLOutDiffuse[pixel] = 0.0;
        _AgesMLOutSpecular[pixel] = 0.0;
        return;
    }
    if (_AgesMLSpatialEnabled == 0u)
    {
        _AgesMLOutDiffuse[pixel] = centerDiffuse;
        _AgesMLOutSpecular[pixel] = AgesMLIsLightingValid(centerSpecular) ? centerSpecular : 0.0;
        return;
    }

    float shadingConfidence = _AgesMLConfidence[pixel];
    float maxConfidenceFrames = AgesMLMaxFramesFromConfidence(shadingConfidence, _AgesMLMaxFramesAccumulated);

    // Boost the filter until enough frames exist to trust temporal variance.
    // Quantised the same way as the stored frame count.
    float quantized = AgesMLUnpackNumFrames((float)AgesMLPackNumFrames(maxConfidenceFrames));
    float maxDisocclusionFrames = min(_AgesMLSpatialMaxDisocclusionFrames, quantized - 1.0);
    float disocclusion = 0.0;
    if (maxDisocclusionFrames > 0.0)
        disocclusion = 1.0 - saturate((numFrames - 1.0) / maxDisocclusionFrames);

    uint2 shared2 = threadId.xy + AGES_ML_BORDER;
    float4 moments = 0.0;
    if (disocclusion > 0.01)
    {
        // Too little history: use spatial moments.
        float weightSum = 0.0;
        for (int y = -AGES_ML_BORDER; y <= AGES_ML_BORDER; ++y)
        {
            for (int x = -AGES_ML_BORDER; x <= AGES_ML_BORDER; ++x)
            {
                float w = exp2(-2.0 * (float)(x * x + y * y) / ((AGES_ML_BORDER + 1.0) * (AGES_ML_BORDER + 1.0)));
                moments += gAgesMLSharedMoments[shared2.y + y][shared2.x + x] * w;
                weightSum += w;
            }
        }
        moments /= weightSum;
    }
    else
    {
        moments = gAgesMLSharedMoments[shared2.y][shared2.x];
    }

    float diffuseStdDev = sqrt(max(moments.y - moments.x * moments.x, 0.0));
    float specularStdDev = sqrt(max(moments.w - moments.z * moments.z, 0.0));
    bool filterDiffuse = false;
    bool filterSpecular = false;
    if (disocclusion > 0.01)
    {
        diffuseStdDev *= _AgesMLSpatialDiffuseVarianceScale;
        specularStdDev *= _AgesMLSpatialSpecularVarianceScale;
        // Little relative error is left for the upscaler to remove.
        filterDiffuse = diffuseStdDev / max(moments.x, 0.1) > 0.2;
        filterSpecular = specularStdDev / max(moments.z, 0.1) > 0.2 && maxConfidenceFrames >= 4.0;
    }
    else
    {
        float2 historyStdDev = AgesMLHistoryConfidenceStdDev(threadId.xy);
        bool2 noisy = historyStdDev > _AgesMLSpatialHistoryStdDevThreshold;
        if ((maxConfidenceFrames >= 8.0 || any(noisy)) && _AgesMLMaxFramesAccumulated > 1.0)
        {
            filterDiffuse = diffuseStdDev / max(moments.x, 0.1) > 0.5 || noisy.x;
            filterSpecular = specularStdDev / max(moments.z, 0.1) > 0.5 || noisy.y;
        }
    }

    float3 diffuseSum = centerDiffuse;
    float3 specularSum = centerSpecular;
    float diffuseWeightSum = 1.0;
    float specularWeightSum = 1.0;
    uint numSamples = (uint)(lerp((float)_AgesMLSpatialNumSamples, 2.0 * _AgesMLSpatialNumSamples, disocclusion) + 0.5);

    if (_AgesMLSpatialKernelRadius > 0.0 && (filterDiffuse || filterSpecular))
    {
        float depth;
        float3 position = AgesMLRelPosition(pixel, depth);
        float3 normal = AgesMLSurfaceNormal(pixel);
        float4 plane = float4(normal, dot(position, normal));
        // A 2x2 seed keeps the taps coherent, which matters full screen.
        uint2 seed = AgesMLRandomSeed(pixel % 2u, _AgesMLStateFrameIndex);
        float halfAngle = AgesMLSpecularLobeHalfAngle(AgesMLSurfaceRoughness(pixel)) + 0.01;
        halfAngle *= lerp(1.0, 2.0, disocclusion);
        halfAngle = clamp(halfAngle, 0.01, AGES_ML_PI * 0.5);

        for (uint i = 0u; i < numSamples; ++i)
        {
            float2 offset = AgesMLConcentricDisk(AgesMLHammersley(i, numSamples, seed)) * _AgesMLSpatialKernelRadius;
            int2 neighbor = int2(float2(pixel) + offset + 0.5);
            if (any(neighbor < 0) || any(neighbor >= int2(_AgesMLViewSize)))
                continue;

            float neighborDepth;
            float3 neighborPosition = AgesMLRelPosition(uint2(neighbor), neighborDepth);
            float planeDistance = abs(dot(float4(neighborPosition, -1.0), plane));
            float relative = planeDistance / max(depth, 1e-4);
            float depthWeight = exp2(-_AgesMLSpatialDepthWeightScale * relative * relative);
            float angle = acos(saturate(dot(normal, AgesMLSurfaceNormal(neighbor))));

            if (filterDiffuse)
            {
                float3 s = _AgesMLDiffuse[neighbor];
                if (AgesMLIsLightingValid(s))
                {
                    float delta = abs(AgesMLDenoiseLuma(centerDiffuse) - AgesMLDenoiseLuma(s));
                    float w = depthWeight * (1.0 - saturate(angle)) * exp2(-delta / max(diffuseStdDev, 0.001));
                    diffuseSum += s * w;
                    diffuseWeightSum += w;
                }
            }
            if (filterSpecular)
            {
                float3 s = _AgesMLSpecular[neighbor];
                if (AgesMLIsLightingValid(s))
                {
                    float delta = abs(AgesMLDenoiseLuma(centerSpecular) - AgesMLDenoiseLuma(s));
                    float w = depthWeight * (1.0 - saturate(angle / halfAngle)) * exp2(-delta / max(specularStdDev, 0.001));
                    specularSum += s * w;
                    specularWeightSum += w;
                }
            }
        }
    }

    _AgesMLOutDiffuse[pixel] = diffuseSum / diffuseWeightSum;
    _AgesMLOutSpecular[pixel] = specularSum / specularWeightSum;
}

#endif // AGES_ML_DENOISE_SPATIAL_HLSL
