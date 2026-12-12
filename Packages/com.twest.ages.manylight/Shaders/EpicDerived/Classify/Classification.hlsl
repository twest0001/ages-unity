// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/StochasticLighting/StochasticLightingTileClassification.usf
// Original: Engine/Shaders/Private/MegaLights/MegaLights.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Entry points:
//   AgesMLDownsample    downsampled depth and normal at the jittered pixel
//   AgesMLClassify      tile mask, history reprojection and per-pixel record,
//                       depth kept for the next frame
// Changed: no groupshared depth cache for the upsample weights; one tile type
// (lit) in place of the material-model permutations; history is rejected on
// depth and frame count, not on normal or material.
//
// The adapter includes this after defining:
//   float  AgesMLDeviceDepth(uint2 pixel)
//   bool   AgesMLIsSurface(uint2 pixel)               lit geometry here
//   float  AgesMLLinearDepth(float deviceZ)
//   float3 AgesMLSurfaceNormal(uint2 pixel)           world, unit
//   float3 AgesMLRelPositionAt(float2 pixelCentre, float deviceZ)  camera-relative
//   float2 AgesMLMotion(uint2 pixel)                  uv now minus uv last frame
//   float  AgesMLPrevLinearDepth(float3 relPosition)  depth the point had last frame
//   float  AgesMLNoise(uint2 pixel, uint frame)       value in [0, 1)
#ifndef AGES_ML_CLASSIFICATION_HLSL
#define AGES_ML_CLASSIFICATION_HLSL

#include "../Denoise/DenoiseCommon.hlsl"

Texture2D<float> _AgesMLDepthHistory;          // linear depth of last frame
Texture2D<uint> _AgesMLFrameCountHistory;
SamplerState sampler_AgesMLPointClamp;

RWTexture2D<float> _AgesMLOutDownsampledDepth;
RWTexture2D<unorm float4> _AgesMLOutDownsampledNormal;
RWTexture2D<uint> _AgesMLOutTileMask;
RWTexture2D<uint> _AgesMLOutPackedPixel;
RWTexture2D<uint2> _AgesMLOutHistoryCoord;
RWTexture2D<float> _AgesMLOutDepthHistory;

uint2 _AgesMLViewSize;
uint2 _AgesMLDownsampledSize;
uint2 _AgesMLTileCount;
uint2 _AgesMLHistoryCoordShift;
float4 _AgesMLHistorySubPixelGrid;     // xy size, zw 1/size
float4 _AgesMLHistoryBufferSize;       // xy size, zw 1/size
float _AgesMLHistoryDistanceThreshold;
uint _AgesMLHistoryValid;

groupshared uint gAgesMLTileBits;

[numthreads(AGES_ML_TILE_SIZE, AGES_ML_TILE_SIZE, 1)]
void AgesMLDownsample(uint3 dispatchId : SV_DispatchThreadID)
{
    uint2 coord = dispatchId.xy;
    if (any(coord >= _AgesMLDownsampledSize))
        return;
    uint2 pixel = min(coord * _AgesMLDownsample + AgesMLSampleJitter(coord, _AgesMLDownsample), _AgesMLViewSize - 1u);
    bool surface = AgesMLIsSurface(pixel);
    _AgesMLOutDownsampledDepth[coord] = surface ? AgesMLDeviceDepth(pixel) : -1.0;
    _AgesMLOutDownsampledNormal[coord] = float4(surface ? AgesMLSurfaceNormal(pixel) * 0.5 + 0.5 : 0.0, 0.0);
}

float AgesMLNormalWeight(float3 a, float3 b)
{
    // Drops to 0.01 at 90 degrees.
    const float invThreshold = 0.9 * 2.0 / 3.14159265;
    float angle = acos(saturate(dot(a, b)));
    float w = 1.0 - saturate(angle * invThreshold);
    return w * w;
}

// Weight of one of the four nearby samples for this pixel.
float AgesMLUpsampleWeight(uint i, int2 coord, uint2 pixel, float3 position, float3 normal, float depth,
                           bool checkerboard, bool sampled)
{
    float4 plane = float4(normal, dot(position, normal));
    float w = 0.0;
    if (!any(coord < 0) && !any(coord >= int2(_AgesMLDownsampledSize)))
    {
        uint2 samplePixel = min(uint2(coord) * _AgesMLDownsample + AgesMLSampleJitter(coord, _AgesMLDownsample), _AgesMLViewSize - 1u);
        if (AgesMLIsSurface(samplePixel))
        {
            float2 delta = float2(int2(samplePixel) - int2(pixel));
            if (checkerboard)
                w = sampled ? (i == 0u ? 1.0 : 0.0) : 0.25;
            else
                w = max(2.0 - abs(delta.x), 0.0) * max(2.0 - abs(delta.y), 0.0);
            float3 samplePosition = AgesMLRelPositionAt(float2(samplePixel) + 0.5, AgesMLDeviceDepth(samplePixel));
            float relative = abs(dot(float4(samplePosition, -1.0), plane)) / max(depth, 1e-4);
            w *= exp2(-5000.0 * relative * relative);
            w *= AgesMLNormalWeight(normal, AgesMLSurfaceNormal(samplePixel));
        }
    }
    return w;
}

// Stochastic choice of the downsampled sample a full-resolution pixel reads.
uint AgesMLUpsampleChoice(uint packed, uint2 pixel, float3 position, float3 normal, float depth)
{
    int2 offsets[4];
    int2 base;
    bool checkerboard = _AgesMLDownsample.y == 1u;
    if (checkerboard)
    {
        offsets[0] = int2(0, 0);
        offsets[1] = int2((pixel.x % 2u) == 0u ? -1 : 1, 0);
        offsets[2] = int2(0, -1);
        offsets[3] = int2(0, 1);
        base = int2(pixel / _AgesMLDownsample);
    }
    else
    {
        offsets[0] = int2(0, 0);
        offsets[1] = int2(1, 0);
        offsets[2] = int2(0, 1);
        offsets[3] = int2(1, 1);
        base = int2(floor((float2(pixel) + 0.5) / 2.0 - 0.5));
    }

    // Checkerboard: a pixel that was sampled takes its own sample, any other
    // takes its four neighbours evenly.
    bool sampled = uint(base.x) * _AgesMLDownsample.x + AgesMLSampleJitter(uint2(base), _AgesMLDownsample).x == pixel.x;

    float4 weights = float4(
        AgesMLUpsampleWeight(0u, base + offsets[0], pixel, position, normal, depth, checkerboard, sampled),
        AgesMLUpsampleWeight(1u, base + offsets[1], pixel, position, normal, depth, checkerboard, sampled),
        AgesMLUpsampleWeight(2u, base + offsets[2], pixel, position, normal, depth, checkerboard, sampled),
        AgesMLUpsampleWeight(3u, base + offsets[3], pixel, position, normal, depth, checkerboard, sampled));

    float total = dot(weights, 1.0);
    bool valid = total >= 0.01;
    bool fallback = false;
    if (!valid)
    {
        valid = total >= 0.0001;
        fallback = true;
    }
    uint2 choice = AgesMLStochasticBilinearOffset(AgesMLNoise(pixel, _AgesMLStateFrameIndex), weights);
    return AgesMLSetStochasticSample(packed, choice, valid, fallback);
}

bool3 AgesMLDepthTaps(float4 depths, float expected, float threshold, uint3 pick)
{
    float4 d = depths.wzxy;
    float3 v = float3(d[pick.x], d[pick.y], d[pick.z]);
    return abs(v - expected) < threshold;
}

bool3 AgesMLCountTaps(uint4 counts, uint3 pick)
{
    uint4 c = counts.wzxy;
    uint3 v = uint3(c[pick.x], c[pick.y], c[pick.z]);
    return v > 0u;
}

uint AgesMLReproject(uint packed, uint2 pixel, float3 position, float3 normal, out uint2 encoded)
{
    float2 uv = (float2(pixel) + 0.5) / float2(_AgesMLViewSize);
    float2 historyUV = uv - AgesMLMotion(pixel);
    bool onScreen = _AgesMLHistoryValid != 0u && all(historyUV >= 0.0) && all(historyUV <= 1.0);
    float2 halfTexel = 0.5 * _AgesMLHistoryBufferSize.zw;
    historyUV = clamp(historyUV, halfTexel, 1.0 - halfTexel);

    float2 historyCoord = historyUV * _AgesMLHistoryBufferSize.xy - 0.5;
    encoded = AgesMLEncodeHistoryCoord(historyCoord, _AgesMLHistorySubPixelGrid.xy);
    float4 decoded = AgesMLDecodeHistoryCoord(encoded, _AgesMLHistoryCoordShift, _AgesMLHistorySubPixelGrid.zw);
    historyCoord = decoded.xy;
    float2 bilinear = decoded.zw;
    if (onScreen)
    {
        float3 view = normalize(-position);
        float nov = dot(normal, view);
        float expected = AgesMLPrevLinearDepth(position);
        // The threshold rises at grazing angles, where jitter shifts depth most.
        float threshold = expected * _AgesMLHistoryDistanceThreshold / lerp(0.1, 1.0, saturate(nov));

        // 12 texels of a Catmull-Rom footprint read with four gathers:
        //    0x | 1x
        // 0y 0z | 1y 1z
        // -------------
        // 2x 2y | 3x 3y
        //    2z | 3z
        float2 uv0 = (historyCoord + float2(0.0, 0.0)) * _AgesMLHistoryBufferSize.zw;
        float2 uv1 = (historyCoord + float2(2.0, 0.0)) * _AgesMLHistoryBufferSize.zw;
        float2 uv2 = (historyCoord + float2(0.0, 2.0)) * _AgesMLHistoryBufferSize.zw;
        float2 uv3 = (historyCoord + float2(2.0, 2.0)) * _AgesMLHistoryBufferSize.zw;

        bool3 q0 = AgesMLDepthTaps(_AgesMLDepthHistory.GatherRed(sampler_AgesMLPointClamp, uv0), expected, threshold, uint3(1, 2, 3));
        bool3 q1 = AgesMLDepthTaps(_AgesMLDepthHistory.GatherRed(sampler_AgesMLPointClamp, uv1), expected, threshold, uint3(0, 2, 3));
        bool3 q2 = AgesMLDepthTaps(_AgesMLDepthHistory.GatherRed(sampler_AgesMLPointClamp, uv2), expected, threshold, uint3(0, 1, 3));
        bool3 q3 = AgesMLDepthTaps(_AgesMLDepthHistory.GatherRed(sampler_AgesMLPointClamp, uv3), expected, threshold, uint3(0, 1, 2));

        // History texels without lighting must not be read.
        q0 = q0 && AgesMLCountTaps(_AgesMLFrameCountHistory.GatherRed(sampler_AgesMLPointClamp, uv0), uint3(1, 2, 3));
        q1 = q1 && AgesMLCountTaps(_AgesMLFrameCountHistory.GatherRed(sampler_AgesMLPointClamp, uv1), uint3(0, 2, 3));
        q2 = q2 && AgesMLCountTaps(_AgesMLFrameCountHistory.GatherRed(sampler_AgesMLPointClamp, uv2), uint3(0, 1, 3));
        q3 = q3 && AgesMLCountTaps(_AgesMLFrameCountHistory.GatherRed(sampler_AgesMLPointClamp, uv3), uint3(0, 1, 2));

        if (all(q0) && all(q1) && all(q2) && all(q3))
            packed |= 0x80u;

        bool4 taps = bool4(q0.z, q1.y, q2.y, q3.x);
        float4 weights = float4((1.0 - bilinear.y) * (1.0 - bilinear.x), (1.0 - bilinear.y) * bilinear.x,
                                bilinear.y * (1.0 - bilinear.x), bilinear.y * bilinear.x);
        // Tiny weights would be blown up by renormalisation.
        taps = taps && (weights > 0.01);
        packed = AgesMLSetHistoryTapValidity(packed, taps);
    }
    return packed;
}

[numthreads(AGES_ML_TILE_SIZE, AGES_ML_TILE_SIZE, 1)]
void AgesMLClassify(uint3 groupId : SV_GroupID, uint3 dispatchId : SV_DispatchThreadID, uint groupIndex : SV_GroupIndex)
{
    if (groupIndex == 0u)
        gAgesMLTileBits = 0u;
    GroupMemoryBarrierWithGroupSync();

    uint2 pixel = dispatchId.xy;
    if (all(pixel < _AgesMLViewSize))
    {
        uint packed = AGES_ML_INVALID_PIXEL_DATA;
        uint2 encoded = 0u;
        float linearDepth = -1.0;
        float3 normal = 0.0;
        if (AgesMLIsSurface(pixel))
        {
            InterlockedOr(gAgesMLTileBits, AGES_ML_TILE_BIT_LIT);
            float deviceZ = AgesMLDeviceDepth(pixel);
            linearDepth = AgesMLLinearDepth(deviceZ);
            normal = AgesMLSurfaceNormal(pixel);
            float3 position = AgesMLRelPositionAt(float2(pixel) + 0.5, deviceZ);
            packed = 0u;
            if (any(_AgesMLDownsample != 1u))
                packed = AgesMLUpsampleChoice(packed, pixel, position, normal, linearDepth);
            packed = AgesMLReproject(packed, pixel, position, normal, encoded);
        }
        _AgesMLOutPackedPixel[pixel] = packed & 0xFFu;
        _AgesMLOutHistoryCoord[pixel] = encoded;
        _AgesMLOutDepthHistory[pixel] = linearDepth;
    }
    GroupMemoryBarrierWithGroupSync();

    if (groupIndex == 0u && all(groupId.xy < _AgesMLTileCount))
        _AgesMLOutTileMask[groupId.xy] = gAgesMLTileBits;
}

#endif // AGES_ML_CLASSIFICATION_HLSL
