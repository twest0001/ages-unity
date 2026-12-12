// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VolumetricRenderTarget.usf (ReconstructVolumetricRenderTargetPS)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: a compute kernel; reprojection puts the sample at its distance along
// the unjittered view ray and uses prev_cr_to_clip_unjittered; render target
// mode 2 skips the unused min/max outputs; without min/max depth the scene
// distance comes from the full resolution buffer at the reconstruction pixel.
// Not ported: the side output with fog for translucent surfaces (use
// AgesSkyFogAtPosition on them).
// AGES addition: temporal accumulation (AGES_SKY_CLOUD_TEMPORAL_ACCUMULATION).
// The original keeps each freshly traced sample as it is until the pixel is
// traced again, and leaves the ray-march jitter to TAA/TSR after composition.
// Without a temporal resolve (cameras without TAA, render requests, the scene
// view) that jitter shows as per-pixel speckle on the clouds. Here a fresh
// sample is blended into the reprojected history, which is first clamped to the
// box of the traced neighbourhood so that moving clouds do not ghost. Define
// AGES_SKY_CLOUD_TEMPORAL_ACCUMULATION 0 for the original behaviour.
//
// Dispatch over clouds.reconstruct_size in render target modes 0 and 2 (modes 1
// and 3 compose the trace targets directly). Binds AgesSkyCloudTrace,
// ...Secondary, ...Depth, AgesSkyCloudHistory, ...Secondary, ...Depth (last
// frame's outputs) and the three AgesSkyCloudReconstruct*Uav.
//
// Define AGES_SKY_CLOUD_MIN_AND_MAX_DEPTH 0 to reconstruct mode 0 from a single
// depth (the original's path without compute); the compose pass must match.

#ifndef AGES_SKY_CLOUD_RECONSTRUCT_HLSL
#define AGES_SKY_CLOUD_RECONSTRUCT_HLSL

#ifndef AGES_SKY_CLOUD_MIN_AND_MAX_DEPTH
#define AGES_SKY_CLOUD_MIN_AND_MAX_DEPTH 1
#endif

#include "../../../ShaderLibrary/Clouds/ages_sky_cloud_bindings.hlsl"
#include "AgesSkyCloudLayer.hlsl"

// Depths beyond a half float are the far depth.
#define AGES_SKY_CLOUD_HALF_MAX_KM 65504.0

#ifndef AGES_SKY_CLOUD_TEMPORAL_ACCUMULATION
#define AGES_SKY_CLOUD_TEMPORAL_ACCUMULATION 1
#endif
// Weight of a freshly traced sample against the history. Each reconstruction
// pixel is traced once per trace block (every 4 frames at downsample 2), so 0.2
// averages about 9 traces, a third of a second at 60 frames per second.
#ifndef AGES_SKY_CLOUD_NEW_SAMPLE_WEIGHT
#define AGES_SKY_CLOUD_NEW_SAMPLE_WEIGHT 0.2
#endif

struct AgesSkyCloudSampleSet
{
    float4 color;
    float4 secondary;
    float4 depth; // x cloud front, y scene, z closest scene, w furthest scene
};

AgesSkyCloudSampleSet AgesSkyCloudFixupDepth(AgesSkyCloudSampleSet s)
{
    s.depth = min(s.depth, AGES_SKY_CLOUD_HALF_MAX_KM);
    return s;
}

AgesSkyCloudSampleSet AgesSkyCloudLoadTrace(int2 coord)
{
    int3 c = int3(clamp(coord, 0, int2(AgesSky.clouds.trace_size.xy) - 1), 0);
    AgesSkyCloudSampleSet s;
    s.color = AGES_SKY_LOAD(AgesSkyCloudTrace, c);
    s.secondary = AGES_SKY_LOAD(AgesSkyCloudTraceSecondary, c);
    s.depth = AGES_SKY_LOAD(AgesSkyCloudTraceDepth, c);
    return s;
}

// Bilinear, uv over the view rect.
AgesSkyCloudSampleSet AgesSkyCloudSampleTrace(float2 uv)
{
    float2 bufferSize;
    AgesSkyCloudTrace.GetDimensions(bufferSize.x, bufferSize.y);
    float2 viewSize = AgesSky.clouds.trace_size.xy;
    float2 bufferUv = clamp(uv * viewSize / bufferSize, 0.5 / bufferSize, (viewSize - 0.5) / bufferSize);
    AgesSkyCloudSampleSet s;
    s.color = AGES_SKY_SAMPLE_LEVEL(AgesSkyCloudTrace, AgesSkyLinearClampSampler, bufferUv, 0.0);
    s.secondary = AGES_SKY_SAMPLE_LEVEL(AgesSkyCloudTraceSecondary, AgesSkyLinearClampSampler, bufferUv, 0.0);
    s.depth = AGES_SKY_SAMPLE_LEVEL(AgesSkyCloudTraceDepth, AgesSkyLinearClampSampler, bufferUv, 0.0);
    return s;
}

AgesSkyCloudSampleSet AgesSkyCloudSampleHistory(float2 uv)
{
    float2 bufferUv = clamp(uv * AgesSky.clouds.reconstruct_uv.xy, 0.0, AgesSky.clouds.reconstruct_uv.zw);
    AgesSkyCloudSampleSet s;
    s.color = AGES_SKY_SAMPLE_LEVEL(AgesSkyCloudHistory, AgesSkyLinearClampSampler, bufferUv, 0.0);
    s.secondary = AGES_SKY_SAMPLE_LEVEL(AgesSkyCloudHistorySecondary, AgesSkyLinearClampSampler, bufferUv, 0.0);
    s.depth = AGES_SKY_SAMPLE_LEVEL(AgesSkyCloudHistoryDepth, AgesSkyLinearClampSampler, bufferUv, 0.0);

    // History was written with last frame's exposure.
    float correction = AgesSkyPreExposure() / max(AgesSky.clouds.reprojection.w, 1.0e-6);
    s.color.rgb *= correction;
    s.secondary.rgb *= correction;
    return s;
}

static const int2 AgesSkyCloudNeighbours[8] = {
    int2(1, 0), int2(1, 1), int2(0, 1), int2(-1, 1), int2(-1, 0), int2(-1, -1), int2(0, -1), int2(1, -1)
};

bool AgesSkyCloudIsFiniteSet(AgesSkyCloudSampleSet s)
{
    return all(isfinite(s.color)) && all(isfinite(s.secondary)) && all(isfinite(s.depth.xy));
}

AgesSkyCloudSampleSet AgesSkyCloudClearSet()
{
    AgesSkyCloudSampleSet s;
    s.color = float4(0.0, 0.0, 0.0, 1.0);
    s.secondary = float4(0.0, 0.0, 0.0, 1.0);
    s.depth = 1000.0;
    return s;
}

// AGES addition (see the top of the file): the fresh sample `newData`, traced at
// `centerSample`, blended into `history` after clamping the history to the box
// of the 3x3 traced neighbourhood. Depths stay those of the fresh sample.
// Returns through ages_result so the function has one return.
void AgesSkyCloudAccumulateBody(AgesSkyCloudSampleSet newData, AgesSkyCloudSampleSet history, int2 centerSample, inout AgesSkyCloudSampleSet ages_result)
{
#if AGES_SKY_CLOUD_TEMPORAL_ACCUMULATION
    if (!AgesSkyCloudIsFiniteSet(history))
        { ages_result = newData; return; }
    float4 colorMin = newData.color;
    float4 colorMax = newData.color;
    float4 secondaryMin = newData.secondary;
    float4 secondaryMax = newData.secondary;
    [unroll] for (int i = 0; i < 8; ++i)
    {
        AgesSkyCloudSampleSet neighbour = AgesSkyCloudLoadTrace(centerSample + AgesSkyCloudNeighbours[i]);
        colorMin = min(colorMin, neighbour.color);
        colorMax = max(colorMax, neighbour.color);
        secondaryMin = min(secondaryMin, neighbour.secondary);
        secondaryMax = max(secondaryMax, neighbour.secondary);
    }
    AgesSkyCloudSampleSet result = newData;
    result.color = lerp(clamp(history.color, colorMin, colorMax), newData.color, AGES_SKY_CLOUD_NEW_SAMPLE_WEIGHT);
    result.secondary =
        lerp(clamp(history.secondary, secondaryMin, secondaryMax), newData.secondary, AGES_SKY_CLOUD_NEW_SAMPLE_WEIGHT);
    { ages_result = result; return; }
#else
    { ages_result = newData; return; }
#endif
}

AgesSkyCloudSampleSet AgesSkyCloudAccumulate(AgesSkyCloudSampleSet newData, AgesSkyCloudSampleSet history, int2 centerSample)
{
    AgesSkyCloudSampleSet ages_result = (AgesSkyCloudSampleSet)0;
    AgesSkyCloudAccumulateBody(newData, history, centerSample, ages_result);
    return ages_result;
}

// Returns through ages_result so the function has one return.
void AgesSkyCloudReconstructBody(uint2 pixel, inout AgesSkyCloudSampleSet ages_result)
{
    uint mode = AgesSky.clouds.render.x;
    uint downsample = max(AgesSky.clouds.tracing_pixel.z, 1u); // AGES-AXIS-OK: downsample factor
    int2 centerSample = int2(pixel / downsample);
    float2 screenUv = (pixel + 0.5) * AgesSky.clouds.reconstruct_size.zw;

    if (AgesSky.clouds.render.w == 0u)
        { ages_result = AgesSkyCloudSampleTrace(screenUv); return; } // no history

    bool useNewSample = all(pixel - uint2(centerSample) * downsample == AgesSky.clouds.tracing_pixel.xy);

    // Reproject with the traced cloud front as the surface.
    float sampleDepthKm = AgesSkyCloudLoadTrace(centerSample).depth.x;
    float3 originCR, direction;
    AgesSkyCloudViewRay(screenUv, originCR, direction);
    float3 positionCR = originCR + direction * (sampleDepthKm * AgesSkyKmToWorld());
    float4 previousClip = mul(AgesSky.view.prev_cr_to_clip_unjittered, float4(positionCR, 1.0));
    float2 previousUv = AgesSkyNdcToUv(previousClip.xy / previousClip.w);
    // Nearby cloud is a poor single surface, so it is not reprojected.
    bool validPreviousUv = previousClip.w > 0.0 && all(previousUv > 0.0) && all(previousUv < 1.0) &&
                           sampleDepthKm >= AgesSky.clouds.reprojection.y;

    if (mode == 2u)
    {
        AgesSkyCloudSampleSet result;
        if (useNewSample)
        {
            result = AgesSkyCloudLoadTrace(centerSample);
            if (validPreviousUv)
                result = AgesSkyCloudAccumulate(result, AgesSkyCloudSampleHistory(previousUv), centerSample);
        }
        else if (validPreviousUv)
        {
            result = AgesSkyCloudSampleHistory(previousUv);
        }
        else
        {
            // Line the traced pixels up with their centres so that clouds do
            // not shift when the camera turns quickly.
            float2 offset = -(float2(AgesSky.clouds.tracing_pixel.xy) - (downsample - 1.0) * 0.5);
            result = AgesSkyCloudSampleTrace(screenUv + offset * AgesSky.clouds.reconstruct_size.zw);
        }
        result.secondary = result.color;
        { ages_result = result; return; }
    }

    AgesSkyCloudSampleSet newData = AgesSkyCloudFixupDepth(AgesSkyCloudLoadTrace(centerSample));
    AgesSkyCloudSampleSet history = AgesSkyCloudFixupDepth(AgesSkyCloudSampleHistory(previousUv));
    AgesSkyCloudSampleSet result;

#if AGES_SKY_CLOUD_MIN_AND_MAX_DEPTH
    // Handle disocclusion unless everything seen is far enough to be a backdrop.
    float disableKm = AgesSky.clouds.reprojection.z; // AGES-AXIS-OK: packed distance
    bool applyDisocclusion =
        any(newData.depth.zw < disableKm) || any(history.depth.zw < disableKm) ||
        newData.depth.y < disableKm || history.depth.y < disableKm;
    bool disoccluded = false; // history does not hold this surface (AGES: also stops accumulation)
    if (applyDisocclusion)
    {
        const float thresholdKm = 2.0;
        if (abs(newData.depth.z - newData.depth.w) > thresholdKm && // AGES-AXIS-OK: depth channels
            abs(newData.depth.z - newData.depth.y) < abs(newData.depth.w - newData.depth.y)) // AGES-AXIS-OK: depth channels
            disoccluded = true; // a large depth range: keep the near part fresh
        else if (history.depth.y < newData.depth.y - thresholdKm)
            disoccluded = true; // something moved away: disoccluded
        else if (history.depth.y > newData.depth.y + thresholdKm)
            disoccluded = true; // just covered: history is occluded
    }

    if (useNewSample || disoccluded)
    {
        result = newData;
        if (useNewSample && !disoccluded && validPreviousUv &&
            abs(newData.depth.z - history.depth.z) <= 1.0) // AGES-AXIS-OK: depth channels
            result = AgesSkyCloudAccumulate(newData, history, centerSample);
    }
    else if (validPreviousUv)
    {
        result = history;
        // A large jump of the closest depth is an edge: bilinear history would
        // smear it over the background.
        if (abs(newData.depth.z - history.depth.z) > 1.0) // AGES-AXIS-OK: depth channels
            result = newData;
        if (!AgesSkyCloudIsFiniteSet(result))
            result = AgesSkyCloudClearSet();
    }
    else
    {
        result = AgesSkyCloudSampleTrace(screenUv);
    }
#else
    if (useNewSample)
    {
        result = newData;
        if (validPreviousUv)
        {
            // As for history below: no accumulation across a depth edge.
            AgesSkyCloudSampleSet historyFresh = AgesSkyCloudSampleHistory(previousUv);
            if (abs(newData.depth.y - historyFresh.depth.y) <= max(newData.depth.y, 0.0) * 0.1)
                result = AgesSkyCloudAccumulate(newData, historyFresh, centerSample);
        }
    }
    else if (validPreviousUv)
    {
        result = history;

        // Distance of the scene under this reconstruction pixel.
        uint reconstructDownsample = max(AgesSky.clouds.tracing_pixel.w, 1u);
        float2 fullResPixel = (pixel + 0.5) * reconstructDownsample;
        float2 viewportUv = AgesSkyPixelToViewportUv(fullResPixel);
        int2 depthPixel = min(int2(fullResPixel), int2(AgesSky.view.viewport.xy) - 1);
        float pixelDistanceKm =
            AgesSkyCloudSceneDistance(viewportUv, AGES_SKY_LOAD_SCENE_DEPTH(depthPixel), originCR) * AgesSkyWorldToKm();

        if (abs(pixelDistanceKm - result.depth.y) > pixelDistanceKm * 0.1)
        {
            // A depth edge: take the traced neighbour closest in depth.
            float closest = 99999999.0;
            for (int i = 0; i < 8; ++i)
            {
                AgesSkyCloudSampleSet neighbour = AgesSkyCloudLoadTrace(centerSample + AgesSkyCloudNeighbours[i]);
                float difference = abs(pixelDistanceKm - neighbour.depth.y);
                if (difference < closest)
                {
                    closest = difference;
                    result = neighbour;
                }
            }
        }
        else if (AgesSky.clouds.features.x & AGES_SKY_CLOUD_REPROJECTION_BOX)
        {
            // Keep history inside the box of this frame's neighbourhood.
            float4 colorMin = newData.color;
            float4 colorMax = max(newData.color, 0.0);
            float2 depthMin = newData.depth.xy;
            float2 depthMax = max(newData.depth.xy, 0.0);
            for (int i = 0; i < 8; ++i)
            {
                AgesSkyCloudSampleSet neighbour = AgesSkyCloudLoadTrace(centerSample + AgesSkyCloudNeighbours[i]);
                colorMin = min(colorMin, neighbour.color);
                colorMax = max(colorMax, neighbour.color);
                depthMin = min(depthMin, neighbour.depth.xy);
                depthMax = max(depthMax, neighbour.depth.xy);
            }
            result.color = clamp(result.color, colorMin, colorMax);
            result.depth.xy = clamp(result.depth.xy, depthMin, depthMax);
        }
        if (!AgesSkyCloudIsFiniteSet(result))
            result = AgesSkyCloudClearSet();
        result.secondary = result.color;
    }
    else
    {
        result = AgesSkyCloudSampleTrace(screenUv);
    }
#endif
    { ages_result = result; return; }
}

AgesSkyCloudSampleSet AgesSkyCloudReconstruct(uint2 pixel)
{
    AgesSkyCloudSampleSet ages_result = (AgesSkyCloudSampleSet)0;
    AgesSkyCloudReconstructBody(pixel, ages_result);
    return ages_result;
}

[numthreads(8, 8, 1)]
void AgesSkyCloudReconstructCS(uint3 id : SV_DispatchThreadID)
{
    if (any(float2(id.xy) >= AgesSky.clouds.reconstruct_size.xy))
        return;
    AgesSkyCloudSampleSet result = AgesSkyCloudReconstruct(id.xy);
    AgesSkyCloudReconstructUav[id.xy] = result.color;
    AgesSkyCloudReconstructSecondaryUav[id.xy] = result.secondary;
    AgesSkyCloudReconstructDepthUav[id.xy] = result.depth;
}

// AGES-VARIANT AGES_SKY_CLOUD_MIN_AND_MAX_DEPTH=0
// AGES-VARIANT AGES_SKY_CLOUD_TEMPORAL_ACCUMULATION=0

#endif
