// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/PostProcessHistogramCommon.ush,
//           Engine/Shaders/Private/PostProcessHistogram.usf (bucket weights),
//           Engine/Shaders/Private/PostProcessEyeAdaptation.usf (EyeAdaptationCommon)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Changes: parameters come from the AGES constant block, the histogram is a uint
// buffer, there is no compensation curve, meter mask or pre-exposure.
#ifndef AGES_POST_EXPOSURE_COMMON_INCLUDED
#define AGES_POST_EXPOSURE_COMMON_INCLUDED

#include "../../ShaderLibrary/ages_post_bindings.hlsl"

#define AGES_POST_WEIGHT_ONE 256.0f

float AgesPostLuminance(float3 color)
{
    return max(dot(color, float3(1.0f, 1.0f, 1.0f) / 3.0f), exposure_histogram.z);
}

// The two buckets a luminance falls between and their fixed-point weights.
void AgesPostHistogramBuckets(float luminance, out uint bucket0, out uint bucket1, out uint weight0, out uint weight1)
{
    const float position = log2(luminance) * exposure_histogram.x + exposure_histogram.y;
    const float bucket = saturate(position) * (AGES_POST_HISTOGRAM_BUCKETS - 1);
    bucket0 = min((uint)bucket, (uint)(AGES_POST_HISTOGRAM_BUCKETS - 1));
    bucket1 = min(bucket0 + 1u, (uint)(AGES_POST_HISTOGRAM_BUCKETS - 1));

    float w1 = frac(bucket);
    float w0 = 1.0f - w1;
    if (bucket0 == 0u)
        w0 *= exposure_histogram.w;
    weight0 = (uint)(w0 * AGES_POST_WEIGHT_ONE);
    weight1 = (uint)(w1 * AGES_POST_WEIGHT_ONE);
}

float AgesPostLogLuminanceAtBucket(uint bucket)
{
    const float position = float(bucket) / float(AGES_POST_HISTOGRAM_BUCKETS - 1);
    return (position - exposure_histogram.y) / exposure_histogram.x;
}

// Mean log luminance of the samples between the low and high shares of `sum`.
float AgesPostAverageLuminance(RWStructuredBuffer<uint> histogram)
{
    if (abs(exposure_percent.x - exposure_percent.y) < 0.0001f)
        return 1.0f;

    float sum = 0.0f;
    UNITY_UNROLL for (uint i = 0u; i < AGES_POST_HISTOGRAM_BUCKETS; ++i)
        sum += float(histogram[i]);

    float minSum = sum * exposure_percent.x;
    float maxSum = sum * exposure_percent.y;
    float2 kept = 0.0f;
    UNITY_UNROLL for (uint j = 0u; j < AGES_POST_HISTOGRAM_BUCKETS; ++j)
    {
        float value = float(histogram[j]);
        const float sub = min(value, minSum);
        value -= sub;
        minSum -= sub;
        maxSum -= sub;
        value = min(value, maxSum);
        maxSum -= value;
        kept += float2(AgesPostLogLuminanceAtBucket(j), 1.0f) * value;
    }

    if (kept.y == 0.0f)
        return exposure_percent.z / 0.18f;
    return exp2(kept.x / kept.y);
}

// Exponential close to the target, linear (stops per second) far from it.
float AgesPostAdapt(float oldExposure, float targetExposure, float frameTime)
{
    const float logTarget = log2(targetExposure);
    const float logOld = log2(oldExposure);
    const float diff = logTarget - logOld;

    const float speed = diff > 0.0f ? exposure_adaptation.x : exposure_adaptation.y;
    const float slope = diff > 0.0f ? exposure_adaptation.z : exposure_adaptation.w;

    const float exponential = logOld + diff * (1.0f - exp2(-frameTime * speed)) * slope;
    const float offset = frameTime * speed;
    const float linearStep = logOld < logTarget ? min(logTarget, logOld + offset) : max(logTarget, logOld - offset);

    const float adapted = exp2(abs(diff) > exposure_apply.w ? linearStep : exponential);
    return lerp(adapted, targetExposure, exposure_apply.z);
}

// x: scale for scene colour, y: the target's, z: average luminance, w: compensation.
float4 AgesPostEyeAdaptation(float averageLuminance, float oldScale)
{
    const float targetAverage = clamp(averageLuminance, exposure_percent.z, exposure_percent.w);
    const float target = targetAverage / 0.18f;

    const float compensation = exposure_apply.x;
    const float oldExposure = compensation / (oldScale != 0.0f ? oldScale : 1.0f);
    const float estimated = AgesPostAdapt(oldExposure, target, view_time.x);
    const float smoothed = clamp(estimated, exposure_percent.z / 0.18f, exposure_percent.w / 0.18f);

    return float4(compensation / max(0.0001f, smoothed), compensation / max(0.0001f, target),
                  averageLuminance, compensation);
}

#endif
