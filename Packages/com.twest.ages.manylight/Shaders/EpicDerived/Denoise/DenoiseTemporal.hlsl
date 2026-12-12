// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/MegaLights/MegaLightsDenoiserTemporal.usf
// Original: Engine/Shaders/Private/Quantization.ush
// Original: Engine/Shaders/Private/TextureSampling.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Temporal accumulation of the shaded samples, diffuse and specular apart.
// Entry points: AgesMLDenoiseTemporal, AgesMLClearTemporal.
// Not ported: debug output, 16-bit packing paths.
//
// The adapter includes this after defining:
//   float AgesMLNoise(uint2 pixel, uint frame)      value in [0, 1)
#ifndef AGES_ML_DENOISE_TEMPORAL_HLSL
#define AGES_ML_DENOISE_TEMPORAL_HLSL

#include "DenoiseCommon.hlsl"

Texture2D<uint> _AgesMLTileMask;
Texture2D<float3> _AgesMLDiffuse;
Texture2D<float3> _AgesMLSpecular;
Texture2D<float> _AgesMLConfidence;
Texture2D<float3> _AgesMLDiffuseHistory;
Texture2D<float3> _AgesMLSpecularHistory;
Texture2D<float4> _AgesMLMomentsHistory;
Texture2D<uint> _AgesMLFrameCountHistory;
Texture2D<uint2> _AgesMLHistoryCoord;
Texture2D<uint> _AgesMLPackedPixel;
SamplerState sampler_AgesMLPointClamp;
SamplerState sampler_AgesMLLinearClamp;

RWTexture2D<float3> _AgesMLOutDiffuse;
RWTexture2D<float3> _AgesMLOutSpecular;
RWTexture2D<float4> _AgesMLOutMoments;
RWTexture2D<uint> _AgesMLOutFrameCount;
RWTexture2D<unorm float2> _AgesMLOutHistoryConfidence;

uint2 _AgesMLViewSize;
uint2 _AgesMLTileCount;
uint2 _AgesMLHistoryCoordShift;
float4 _AgesMLHistorySubPixelGrid;     // xy size, zw 1/size
float4 _AgesMLHistoryBufferSize;       // xy size, zw 1/size
float _AgesMLPreExposureCorrection;
float _AgesMLMinFramesForHistoryMiss;
float _AgesMLMaxFramesAccumulated;
float _AgesMLNeighborhoodClampScale;
float3 _AgesMLQuantizationError;

// Keeps lighting inside the range the YCoCg statistics are built for.
#define AGES_ML_LIGHTING_EXPOSURE 16.0
#define AGES_ML_BORDER 2
#define AGES_ML_SHARED_SIZE (AGES_ML_TILE_SIZE + 2 * AGES_ML_BORDER)
#define AGES_ML_MAX_FLOAT16 65504.0

// xyz: YCoCg, w: 1 when valid
groupshared float4 gAgesMLSharedDiffuse[AGES_ML_SHARED_SIZE][AGES_ML_SHARED_SIZE];
groupshared float4 gAgesMLSharedSpecular[AGES_ML_SHARED_SIZE][AGES_ML_SHARED_SIZE];

struct AgesMLNeighborhood
{
    float3 minColor;
    float3 maxColor;
    float3 extent;
};

AgesMLNeighborhood AgesMLGetNeighborhood(uint2 local, float3 center, float clampScale, bool specular)
{
    float weightSum = 1.0;
    float3 sum = center;
    float3 deltaSqSum = 0.0;
    for (int y = -AGES_ML_BORDER; y <= AGES_ML_BORDER; ++y)
    {
        for (int x = -AGES_ML_BORDER; x <= AGES_ML_BORDER; ++x)
        {
            bool isCenter = x == 0 && y == 0;
            bool isCorner = abs(x) == AGES_ML_BORDER && abs(y) == AGES_ML_BORDER;
            if (isCenter || isCorner)
                continue;
            int2 c = int2(local) + AGES_ML_BORDER + int2(x, y);
            float4 s = specular ? gAgesMLSharedSpecular[c.y][c.x] : gAgesMLSharedDiffuse[c.y][c.x];
            float3 delta = s.xyz - center;
            sum += s.xyz;
            // An invalid neighbour holds zero colour and zero weight, but as in
            // the source it still widens the variance.
            deltaSqSum += delta * delta;
            weightSum += s.w;
        }
    }

    float3 mean = sum / weightSum;
    float3 deltaMean = mean - center;
    float3 variance = max(deltaSqSum / weightSum - deltaMean * deltaMean, 0.0);
    float3 stdDev = sqrt(variance);

    AgesMLNeighborhood n;
    // Always keep the centre inside: it restores detail on thin features.
    n.minColor = min(mean - clampScale * stdDev, center);
    n.maxColor = max(mean + clampScale * stdDev, center);
    n.extent = (n.maxColor - n.minColor) * 0.5;
    return n;
}

// Adds a random part of the target's mantissa step, so a slow blend into a
// low-precision target does not stall. The step is cut to a power of two.
float3 AgesMLQuantize(float3 color, float noise)
{
    float3 error = color * _AgesMLQuantizationError;
    error = asfloat(asuint(error) & ~0x007FFFFFu);
    return color + error * noise;
}

float3 AgesMLMakeFinite3(float3 v)
{
    return float3(isfinite(v.x) ? v.x : 0.0, isfinite(v.y) ? v.y : 0.0, isfinite(v.z) ? v.z : 0.0);
}

float2 AgesMLMakeFinite2(float2 v)
{
    return float2(isfinite(v.x) ? v.x : 0.0, isfinite(v.y) ? v.y : 0.0);
}

// History through the five bilinear taps of the source's approximate bicubic.
float3 AgesMLSampleCatmullRom(Texture2D<float3> tex, float2 uv)
{
    float2 size = _AgesMLHistoryBufferSize.xy;
    float2 invSize = _AgesMLHistoryBufferSize.zw;
    float2 position = uv * size;
    float2 iuv = floor(position - 0.5) + 1.0;
    float2 f = position - iuv;
    float2 f2 = f * f;
    float2 twice = f + f;

    float2 offset = (1.25 - f2) * f + 0.5;
    float2 t0 = (0.25 * f2 - 0.0625) * (1.125 - 0.5 * f2.yx);
    float2 w0 = t0 - twice * t0;
    float2 w3 = t0 + twice * t0;

    float2 cuv = (iuv - 0.5) * invSize;
    offset *= invSize;

    float3 sum = tex.SampleLevel(sampler_AgesMLLinearClamp, cuv + float2(-invSize.x, offset.y), 0) * w0.x;
    sum += tex.SampleLevel(sampler_AgesMLLinearClamp, cuv + float2(2.0 * invSize.x, offset.y), 0) * w3.x;
    sum += tex.SampleLevel(sampler_AgesMLLinearClamp, cuv + offset, 0) * (1.0 - w0.x - w3.x - w0.y - w3.y);
    sum += tex.SampleLevel(sampler_AgesMLLinearClamp, cuv + float2(offset.x, -invSize.y), 0) * w0.y;
    sum += tex.SampleLevel(sampler_AgesMLLinearClamp, cuv + float2(offset.x, 2.0 * invSize.y), 0) * w3.y;
    return max(sum, 0.0);
}

float AgesMLGatherDot(float4 gathered, float4 weights)
{
    return dot(gathered.wzxy, weights) / dot(weights, 1.0);
}

float3 AgesMLGatherHistory(Texture2D<float3> tex, float2 uv, float4 weights)
{
    return float3(AgesMLGatherDot(tex.GatherRed(sampler_AgesMLPointClamp, uv), weights),
                  AgesMLGatherDot(tex.GatherGreen(sampler_AgesMLPointClamp, uv), weights),
                  AgesMLGatherDot(tex.GatherBlue(sampler_AgesMLPointClamp, uv), weights));
}

// Clamps one signal's history to the neighbourhood and returns how much it
// can be trusted.
float3 AgesMLClampHistory(float3 history, AgesMLNeighborhood n, out float confidence)
{
    float3 ycocg = AgesMLRgbToYCoCg(history / AGES_ML_LIGHTING_EXPOSURE);
    float3 clamped = clamp(ycocg, n.minColor, n.maxColor);
    // Speed up accumulation when the history is far from the neighbourhood.
    float away = length(abs(clamped - ycocg) / max(n.extent, 0.1 / AGES_ML_LIGHTING_EXPOSURE));
    confidence = saturate(1.0 - away);
    // Soft clamp, to soften history transitions.
    clamped = lerp(clamped, ycocg, confidence);
    return AgesMLYCoCgToRgb(clamped * AGES_ML_LIGHTING_EXPOSURE);
}

[numthreads(AGES_ML_TILE_SIZE, AGES_ML_TILE_SIZE, 1)]
void AgesMLDenoiseTemporal(uint3 groupId : SV_GroupID, uint3 threadId : SV_GroupThreadID, uint3 dispatchId : SV_DispatchThreadID)
{
    if (any(groupId.xy >= _AgesMLTileCount))
        return;
    // Empty tiles are left to AgesMLClearTemporal. The test reads a resource, so
    // it must not return before the barrier below.
    bool lit = (_AgesMLTileMask[groupId.xy] & AGES_ML_TILE_BIT_LIT) != 0u;

    uint2 pixel = dispatchId.xy;

    for (uint sy = threadId.y; sy < AGES_ML_SHARED_SIZE; sy += AGES_ML_TILE_SIZE)
    {
        for (uint sx = threadId.x; sx < AGES_ML_SHARED_SIZE; sx += AGES_ML_TILE_SIZE)
        {
            int2 coord = int2(groupId.xy * AGES_ML_TILE_SIZE) + int2(sx, sy) - AGES_ML_BORDER;
            float4 diffuse = 0.0;
            float4 specular = 0.0;
            bool corner = (sx == 0u || sx + 1u == AGES_ML_SHARED_SIZE) && (sy == 0u || sy + 1u == AGES_ML_SHARED_SIZE);
            if (lit && !corner && all(coord >= 0) && all(coord < int2(_AgesMLViewSize)))
            {
                float3 d = _AgesMLDiffuse[coord];
                float3 s = _AgesMLSpecular[coord];
                if (AgesMLIsLightingValid(d))
                    diffuse = float4(AgesMLRgbToYCoCg(d / AGES_ML_LIGHTING_EXPOSURE), 1.0);
                if (AgesMLIsLightingValid(s))
                    specular = float4(AgesMLRgbToYCoCg(s / AGES_ML_LIGHTING_EXPOSURE), 1.0);
                // Clamp outlier specular.
                float safeY = sqrt(AGES_ML_MAX_FLOAT16);
                if (specular.x >= safeY)
                    specular.xyz *= safeY / specular.x;
            }
            gAgesMLSharedDiffuse[sy][sx] = diffuse;
            gAgesMLSharedSpecular[sy][sx] = specular;
        }
    }
    GroupMemoryBarrierWithGroupSync();

    if (!lit || any(pixel >= _AgesMLViewSize))
        return;

    float4 centerDiffuse = gAgesMLSharedDiffuse[threadId.y + AGES_ML_BORDER][threadId.x + AGES_ML_BORDER];
    float4 centerSpecular = gAgesMLSharedSpecular[threadId.y + AGES_ML_BORDER][threadId.x + AGES_ML_BORDER];
    bool resolvedValid = centerDiffuse.w > 0.0;

    uint packed = _AgesMLPackedPixel[pixel];
    float numFrames = 0.0;
    float3 diffuse = AGES_ML_INVALID_LIGHTING;
    float3 specular = AGES_ML_INVALID_LIGHTING;
    float2 diffuseMoments = 0.0;
    float2 specularMoments = 0.0;
    float2 confidence = 1.0;

    if (AgesMLPixelDataValid(packed))
    {
        float3 currentDiffuse = AgesMLYCoCgToRgb(centerDiffuse.xyz * AGES_ML_LIGHTING_EXPOSURE);
        float3 currentSpecular = AgesMLYCoCgToRgb(centerSpecular.xyz * AGES_ML_LIGHTING_EXPOSURE);
        float diffuseLuma = AgesMLDenoiseLuma(currentDiffuse);
        float specularLuma = AgesMLDenoiseLuma(currentSpecular);
        float2 currentDiffuseMoments = float2(diffuseLuma, min(diffuseLuma * diffuseLuma, AGES_ML_MAX_FLOAT16));
        float2 currentSpecularMoments = float2(specularLuma, min(specularLuma * specularLuma, AGES_ML_MAX_FLOAT16));

        if (AgesMLAnyHistoryValid(packed))
        {
            float4 decoded = AgesMLDecodeHistoryCoord(_AgesMLHistoryCoord[pixel], _AgesMLHistoryCoordShift, _AgesMLHistorySubPixelGrid.zw);
            float2 historyCoord = decoded.xy;
            float2 bilinear = decoded.zw;
            float2 gatherUV = (historyCoord + 1.0) * _AgesMLHistoryBufferSize.zw;
            float4 weights = float4((1.0 - bilinear.y) * (1.0 - bilinear.x), (1.0 - bilinear.y) * bilinear.x,
                                    bilinear.y * (1.0 - bilinear.x), bilinear.y * bilinear.x);
            bool4 valid = AgesMLHistoryTapValidity(packed);
            weights *= float4(valid.x ? 1.0 : 0.0, valid.y ? 1.0 : 0.0, valid.z ? 1.0 : 0.0, valid.w ? 1.0 : 0.0);
            // The classification only keeps taps with a weight over 0.01.
            weights = max(weights, 0.0);
            if (dot(weights, 1.0) <= 0.0)
                weights = float4(1.0, 0.0, 0.0, 0.0);

            float3 historyDiffuse;
            float3 historySpecular;
            if (AgesMLBicubicValid(packed))
            {
                float2 uv = (historyCoord + 0.5 + bilinear) * _AgesMLHistoryBufferSize.zw;
                historyDiffuse = AgesMLSampleCatmullRom(_AgesMLDiffuseHistory, uv);
                historySpecular = AgesMLSampleCatmullRom(_AgesMLSpecularHistory, uv);
            }
            else
            {
                historyDiffuse = AgesMLGatherHistory(_AgesMLDiffuseHistory, gatherUV, weights);
                historySpecular = AgesMLGatherHistory(_AgesMLSpecularHistory, gatherUV, weights);
            }

            float4 moments = float4(AgesMLGatherDot(_AgesMLMomentsHistory.GatherRed(sampler_AgesMLPointClamp, gatherUV), weights),
                                    AgesMLGatherDot(_AgesMLMomentsHistory.GatherGreen(sampler_AgesMLPointClamp, gatherUV), weights),
                                    AgesMLGatherDot(_AgesMLMomentsHistory.GatherBlue(sampler_AgesMLPointClamp, gatherUV), weights),
                                    AgesMLGatherDot(_AgesMLMomentsHistory.GatherAlpha(sampler_AgesMLPointClamp, gatherUV), weights));

            // Correct the history for this frame's exposure.
            float correction = _AgesMLPreExposureCorrection;
            historyDiffuse *= correction;
            historySpecular *= correction;
            float2 historyDiffuseMoments = moments.xy * float2(correction, correction * correction);
            float2 historySpecularMoments = moments.zw * float2(correction, correction * correction);
            historyDiffuseMoments.y = min(historyDiffuseMoments.y, AGES_ML_MAX_FLOAT16);
            historySpecularMoments.y = min(historySpecularMoments.y, AGES_ML_MAX_FLOAT16);

            float4 countWeights = weights;
            float4 counts = float4(_AgesMLFrameCountHistory.GatherRed(sampler_AgesMLPointClamp, gatherUV));
            float historyFrames = AgesMLUnpackNumFrames(AgesMLGatherDot(counts, countWeights));

            float shadingConfidence = _AgesMLConfidence[pixel];
            float maxConfidenceFrames = AgesMLMaxFramesFromConfidence(shadingConfidence, _AgesMLMaxFramesAccumulated);
            // A confident pixel cannot ghost much: relax the clamp.
            float clampScale = _AgesMLNeighborhoodClampScale * (1.0 + 3.0 * saturate((4.0 - maxConfidenceFrames) / 2.0));

            if (resolvedValid)
            {
                AgesMLNeighborhood nd = AgesMLGetNeighborhood(threadId.xy, centerDiffuse.xyz, clampScale, false);
                AgesMLNeighborhood ns = AgesMLGetNeighborhood(threadId.xy, centerSpecular.xyz, clampScale, true);
                float diffuseConfidence;
                float specularConfidence;
                float3 clampedDiffuse = AgesMLClampHistory(historyDiffuse, nd, diffuseConfidence);
                float3 clampedSpecular = AgesMLClampHistory(historySpecular, ns, specularConfidence);
                confidence = float2(diffuseConfidence, specularConfidence);

                float maxDiffuseFrames = min(lerp(_AgesMLMinFramesForHistoryMiss, _AgesMLMaxFramesAccumulated, diffuseConfidence), maxConfidenceFrames);
                float maxSpecularFrames = min(lerp(_AgesMLMinFramesForHistoryMiss, _AgesMLMaxFramesAccumulated, specularConfidence), maxConfidenceFrames);
                float diffuseFrames = min(historyFrames + 1.0, maxDiffuseFrames);
                float specularFrames = min(historyFrames + 1.0, maxSpecularFrames);
                numFrames = lerp(diffuseFrames, specularFrames, 0.5);

                float diffuseAlpha = 1.0 / diffuseFrames;
                diffuse = lerp(clampedDiffuse, currentDiffuse, diffuseAlpha);
                diffuseMoments = lerp(historyDiffuseMoments, currentDiffuseMoments, diffuseAlpha);
                float specularAlpha = 1.0 / specularFrames;
                specular = lerp(clampedSpecular, currentSpecular, specularAlpha);
                specularMoments = lerp(historySpecularMoments, currentSpecularMoments, specularAlpha);

                float noise = AgesMLNoise(pixel, _AgesMLStateFrameIndex);
                diffuse = AgesMLQuantize(diffuse, noise);
                specular = AgesMLQuantize(specular, noise);
            }
            else
            {
                // No samples this frame: pass the history through.
                diffuse = historyDiffuse;
                diffuseMoments = historyDiffuseMoments;
                specular = historySpecular;
                specularMoments = historySpecularMoments;
                numFrames = historyFrames;
            }
        }
        else if (resolvedValid)
        {
            numFrames = 1.0;
            diffuse = currentDiffuse;
            specular = currentSpecular;
            diffuseMoments = currentDiffuseMoments;
            specularMoments = currentSpecularMoments;
        }

        diffuse = AgesMLMakeFinite3(diffuse);
        specular = AgesMLMakeFinite3(specular);
        diffuseMoments = AgesMLMakeFinite2(diffuseMoments);
        specularMoments = AgesMLMakeFinite2(specularMoments);
    }

    _AgesMLOutDiffuse[pixel] = diffuse;
    _AgesMLOutSpecular[pixel] = specular;
    _AgesMLOutMoments[pixel] = float4(diffuseMoments, specularMoments);
    _AgesMLOutHistoryConfidence[pixel] = confidence;
    _AgesMLOutFrameCount[pixel] = AgesMLPackNumFrames(numFrames);
}

// Empty tiles are skipped above, so mark them as holding nothing.
[numthreads(AGES_ML_TILE_SIZE, AGES_ML_TILE_SIZE, 1)]
void AgesMLClearTemporal(uint3 groupId : SV_GroupID, uint3 dispatchId : SV_DispatchThreadID)
{
    uint2 pixel = dispatchId.xy;
    if (any(pixel >= _AgesMLViewSize) || (_AgesMLTileMask[groupId.xy] & AGES_ML_TILE_BIT_LIT) != 0u)
        return;
    _AgesMLOutDiffuse[pixel] = AGES_ML_INVALID_LIGHTING;
    _AgesMLOutSpecular[pixel] = AGES_ML_INVALID_LIGHTING;
    _AgesMLOutMoments[pixel] = 0.0;
    _AgesMLOutFrameCount[pixel] = 0u;
    _AgesMLOutHistoryConfidence[pixel] = float2(1.0, 1.0);
}

#endif // AGES_ML_DENOISE_TEMPORAL_HLSL
