// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/PostProcessHistogramCommon.ush (CalculateBaseLogLuminance,
//           CalculateLogLocalExposure), PostProcessHistogram.usf (bilateral grid weights),
//           PostProcessLocalExposure.usf (SetupLogLuminanceCS, ApplyLocalExposureCS)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Changes: the grid and the blurred luminance are structured buffers, the grid is
// filtered by hand, and the threshold width is bounded instead of infinite.
#ifndef AGES_POST_LOCAL_EXPOSURE_INCLUDED
#define AGES_POST_LOCAL_EXPOSURE_INCLUDED

#include "AgesPostExposureCommon.hlsl"

#define AGES_POST_BLUR_TILE 32u
#define AGES_POST_PASS_LOCAL_EXPOSURE 8u

// Grid: [weight, weight * position] in 1/256 per cell, x then y then depth.
RWStructuredBuffer<uint> _AgesPostGrid;
// Blurred log2 luminance: the result, then a scratch copy of the same size.
RWStructuredBuffer<float> _AgesPostBlurred;

uint2 AgesPostBlurredSize()
{
    return ((uint2)view_view_size.xy + AGES_POST_BLUR_TILE - 1u) / AGES_POST_BLUR_TILE;
}

uint AgesPostGridIndex(uint3 cell)
{
    return ((cell.z * local_exposure_grid.y + cell.y) * local_exposure_grid.x + cell.x) * 2u;
}

void AgesPostGridAccumulate(uint2 pixel, float luminance)
{
    const float position = saturate(log2(luminance) * exposure_histogram.x + exposure_histogram.y);
    const uint depth = local_exposure_grid.z;
    const float slice = position * float(depth - 1u);
    const uint slice0 = min((uint)slice, depth - 1u);
    const uint slice1 = min(slice0 + 1u, depth - 1u);
    const float w1 = frac(slice);
    const float w0 = 1.0f - w1;
    const uint2 cell = min(pixel / local_exposure_grid.w, local_exposure_grid.xy - 1u);

    const uint index0 = AgesPostGridIndex(uint3(cell, slice0));
    InterlockedAdd(_AgesPostGrid[index0], (uint)(w0 * 256.0f));
    InterlockedAdd(_AgesPostGrid[index0 + 1u], (uint)(w0 * position * 256.0f));
    const uint index1 = AgesPostGridIndex(uint3(cell, slice1));
    InterlockedAdd(_AgesPostGrid[index1], (uint)(w1 * 256.0f));
    InterlockedAdd(_AgesPostGrid[index1 + 1u], (uint)(w1 * position * 256.0f));
}

// Trilinear [weight, weight * position] at a pixel and histogram position.
float2 AgesPostGridSample(float2 pixel, float position)
{
    const float3 coord = float3(pixel / float(local_exposure_grid.w) - 0.5f,
                                position * float(local_exposure_grid.z - 1u));
    const float3 base = floor(coord);
    const float3 blend = coord - base;
    const int3 last = (int3)local_exposure_grid.xyz - 1;
    float2 sum = 0.0f;
    UNITY_UNROLL for (uint i = 0u; i < 8u; ++i)
    {
        const int3 offset = int3(i & 1u, (i >> 1) & 1u, (i >> 2) & 1u);
        const float3 w = lerp(1.0f - blend, blend, (float3)offset);
        const uint index = AgesPostGridIndex((uint3)clamp((int3)base + offset, 0, last));
        sum += float2(_AgesPostGrid[index], _AgesPostGrid[index + 1u]) * (w.x * w.y * w.z / 256.0f);
    }
    return sum;
}

float AgesPostBlurredSample(float2 pixel)
{
    const int2 size = (int2)AgesPostBlurredSize();
    const float2 coord = pixel / float(AGES_POST_BLUR_TILE) - 0.5f;
    const int2 base = (int2)floor(coord);
    const float2 blend = coord - floor(coord);
    const int2 a = clamp(base, 0, size - 1);
    const int2 b = clamp(base + 1, 0, size - 1);
    const float top = lerp(_AgesPostBlurred[a.y * size.x + a.x], _AgesPostBlurred[a.y * size.x + b.x], blend.x);
    const float bottom = lerp(_AgesPostBlurred[b.y * size.x + a.x], _AgesPostBlurred[b.y * size.x + b.x], blend.x);
    return lerp(top, bottom, blend.y);
}

float AgesPostThresholdWeight(float threshold, float strength, float x)
{
    return smoothstep(threshold, threshold + 1.0f / max(1.0f - strength, 0.00001f), x);
}

float AgesPostLogLocalExposure(float logLum, float baseLogLum, float logMiddleGrey)
{
    const float detail = logLum - baseLogLum;
    float centered = baseLogLum - logMiddleGrey;
    const float contrast = centered > 0.0f ? local_exposure_contrast.x : local_exposure_contrast.y;

    float m;
    float t;
    if (centered > 0.0f)
    {
        m = max(0.0f, centered - local_exposure_threshold.x);
        t = AgesPostThresholdWeight(local_exposure_threshold.x, local_exposure_threshold.z, abs(centered));
    }
    else
    {
        m = min(0.0f, centered + local_exposure_threshold.y);
        t = AgesPostThresholdWeight(local_exposure_threshold.y, local_exposure_threshold.w, abs(centered));
    }
    const float offset = (centered - m) * (1.0f - t);
    centered -= offset;

    return logMiddleGrey + offset + centered * contrast + detail * local_exposure_contrast.z - logLum;
}

// The gain of one pixel, given its colour before exposure.
float AgesPostLocalExposure(float2 pixel, float3 color, float exposureScale, float compensation)
{
    const float logLum = log2(AgesPostLuminance(color));
    const float logMiddleGrey = log2(0.18f * compensation * local_exposure_contrast.w);

    const float position = saturate(logLum * exposure_histogram.x + exposure_histogram.y);
    const float2 grid = AgesPostGridSample(pixel, position);
    const float blurred = AgesPostBlurredSample(pixel);
    // The grid has no data where no sample fell into the neighbouring slices.
    const float bilateral = grid.x < 0.001f
        ? blurred
        : (grid.y / grid.x - exposure_histogram.y) / exposure_histogram.x;

    const float base = lerp(bilateral, blurred, local_exposure_blur.x) + log2(exposureScale);
    return exp2(AgesPostLogLocalExposure(logLum + log2(exposureScale), base, logMiddleGrey));
}

#endif
