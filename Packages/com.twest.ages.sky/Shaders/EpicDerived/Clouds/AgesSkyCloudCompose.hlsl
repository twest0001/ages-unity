// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VolumetricRenderTarget.usf (ComposeVolumetricRTOverScenePS,
//             ApplyFogToCloudFromUVsAndDepth)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: one shader with the upsampling mode read from the constants; our
// hashes; fog from the fog composite, faded toward a level ray near the horizon
// (an AGES option, off by default). Not ported: water and underwater, MSAA,
// alpha holdout, split screen and stereo.
//
// A full-screen pass over the scene colour: output rgb = pre-exposed luminance,
// a = transmittance, blended as out = src.rgb + dst.rgb * src.a. Pixels without
// cloud are discarded. Binds AgesSkyCloudColor, ...Secondary, ...Depth (the
// reconstruction targets in render target modes 0 and 2, the trace targets in
// modes 1 and 3), scene depth and what the fog lookups read.

#ifndef AGES_SKY_CLOUD_COMPOSE_HLSL
#define AGES_SKY_CLOUD_COMPOSE_HLSL

#ifndef AGES_SKY_CLOUD_MIN_AND_MAX_DEPTH
#define AGES_SKY_CLOUD_MIN_AND_MAX_DEPTH 1    // must match the reconstruction
#endif
#ifndef AGES_SKY_CLOUD_LOCAL_FOG
#define AGES_SKY_CLOUD_LOCAL_FOG 0            // local fog volumes over the clouds
#endif
#ifndef AGES_SKY_FOG_LOCAL_VOLUMES
#define AGES_SKY_FOG_LOCAL_VOLUMES AGES_SKY_CLOUD_LOCAL_FOG
#endif

#include "../Atmosphere/AgesSkyFogComposite.hlsl"
#include "../../../ShaderLibrary/ages_sky_random.hlsl"
#include "../../../ShaderLibrary/Clouds/ages_sky_cloud_bindings.hlsl"
#include "AgesSkyCloudLayer.hlsl"

struct AgesSkyCloudSource
{
    float2 viewSize;    // texels used
    float2 bufferSize;  // texture size
    float2 invBufferSize;
    float downsample;   // full resolution pixels per texel
    bool minMax;
};

AgesSkyCloudSource AgesSkyCloudComposeSource()
{
    uint mode = AgesSky.clouds.render.x;
    bool fromTrace = mode == 1u || mode == 3u;
    uint reconstructDownsample = max(AgesSky.clouds.tracing_pixel.w, 1u);
    uint traceDownsample = max(AgesSky.clouds.tracing_pixel.z, 1u); // AGES-AXIS-OK: downsample factor

    AgesSkyCloudSource source;
    AgesSkyCloudColor.GetDimensions(source.bufferSize.x, source.bufferSize.y);
    source.invBufferSize = 1.0 / source.bufferSize;
    source.viewSize = fromTrace ? AgesSky.clouds.trace_size.xy : AgesSky.clouds.reconstruct_size.xy;
    source.downsample = float(reconstructDownsample * (fromTrace ? traceDownsample : 1u));
    source.minMax = AGES_SKY_CLOUD_MIN_AND_MAX_DEPTH != 0 && mode == 0u;
    return source;
}

int3 AgesSkyCloudTexel(AgesSkyCloudSource source, int2 coord)
{
    return int3(clamp(coord, 0, int2(source.viewSize) - 1), 0);
}

float2 AgesSkyCloudClampUv(AgesSkyCloudSource source, float2 uv)
{
    return clamp(uv, 0.5 * source.invBufferSize, (source.viewSize - 0.51) * source.invBufferSize);
}

float4 AgesSkyCloudSampleColor(AgesSkyCloudSource source, float2 uv)
{
    return AGES_SKY_SAMPLE_LEVEL(AgesSkyCloudColor, AgesSkyLinearClampSampler, AgesSkyCloudClampUv(source, uv), 0.0);
}

float4 AgesSkyCloudSampleDepth(AgesSkyCloudSource source, float2 uv)
{
    return AGES_SKY_SAMPLE_LEVEL(AgesSkyCloudDepth, AgesSkyLinearClampSampler, AgesSkyCloudClampUv(source, uv), 0.0);
}

// Fog between the camera and the cloud front, for the late fog setting.
float4 AgesSkyCloudLateFog(AgesSkyCloudSource source, float2 uv, float depthKm, float4 cloud)
{
    if (!(AgesSky.clouds.features.x & AGES_SKY_CLOUD_APPLY_FOG_LATE))
        return cloud;
    float coverage = saturate(1.0 - cloud.a);
    if (coverage <= 0.0)
        return cloud;

    float2 pixel = uv * source.bufferSize * source.downsample;
    float3 originCR, direction;
    AgesSkyCloudViewRay(AgesSkyPixelToViewportUv(pixel), originCR, direction);
    float3 positionCR = originCR + direction * (depthKm * AgesSkyKmToWorld());
    float4 fog = AgesSkyFogAtPosition(pixel, positionCR, false);
    float3 levelCR; // AGES: near the horizon, fade toward the fog of a level ray (cloudHorizonFadeDeg)
    float horizon = AgesSkyCloudHorizonWeight(positionCR, AgesSkyUp(), levelCR);
    if (horizon > 0.0)
        fog = lerp(fog, AgesSkyFogAtPosition(pixel, levelCR, false), horizon);
    cloud.rgb = cloud.rgb * fog.a + coverage * fog.rgb;
    return cloud;
}

float4 AgesSkyCloudLateFogAtUv(AgesSkyCloudSource source, float2 uv, float4 cloud)
{
    return AgesSkyCloudLateFog(source, uv, AgesSkyCloudSampleDepth(source, uv).x, cloud);
}

// Mode 4 without min/max depth: weight the four texels by how well their scene
// depth matches, and only at depth edges.
float4 AgesSkyCloudBilateral(AgesSkyCloudSource source, float2 screenUv, int2 coords[4], float4 depths[4],
                             float2 offset, float distanceKm)
{
    float4 sceneDepths = float4(depths[0].y, depths[1].y, depths[2].y, depths[3].y);
    // No texel further than the furthest one read, or nothing would match.
    distanceKm = min(distanceKm, max(max(sceneDepths.x, sceneDepths.y),
                                     max(sceneDepths.z, sceneDepths.w))); // AGES-AXIS-OK: depth of texel 2
    float4 difference = abs(distanceKm - sceneDepths);
    float maxDifference = max(max(difference.x, difference.y), max(difference.z, difference.w)); // AGES-AXIS-OK: texel 2

    float4 color = 0.0;
    float2 uv = screenUv;
    float fogDepth = 0.0;
    if (maxDifference > distanceKm * 0.1)
    {
        float4 weights = 1.0 / (difference * 1000.0 + 1.0);
        weights /= dot(weights, 1.0);

        [unroll] for (int i = 0; i < 4; ++i)
        {
            color += weights[i] * AGES_SKY_LOAD(AgesSkyCloudColor, AgesSkyCloudTexel(source, coords[i]));
            fogDepth += weights[i] * depths[i].x;
        }
    }
    else
    {
        uv = (coords[0] + 0.25 + (offset * 0.5 + 0.5) * 0.5) * source.invBufferSize;
        color = AgesSkyCloudSampleColor(source, uv);
        fogDepth = AgesSkyCloudSampleDepth(source, uv).x;
    }
    return AgesSkyCloudLateFog(source, uv, fogDepth, color);
}

// AGES-ENTRY ps
float4 AgesSkyCloudComposePS(float4 position : SV_Position) : SV_Target0
{
    AgesSkyCloudSource source = AgesSkyCloudComposeSource();
    uint upsampling = AgesSky.clouds.render.y;
    float2 pixel = position.xy;
    float2 volumeUv = pixel / source.downsample * source.invBufferSize;

    if (upsampling == 0u)
    {
        // Point sample of the furthest layer.
        float4 color = AGES_SKY_LOAD(AgesSkyCloudSecondary,
                                     AgesSkyCloudTexel(source, int2(volumeUv * source.bufferSize)));
        return AgesSkyCloudLateFog(source, volumeUv, AgesSkyCloudSampleDepth(source, volumeUv).x, color);
    }

    // Four jittered positions, a unit direction each, scaled to the texel size.
    float2 viewSizePixels = AgesSky.view.viewport.xy;
    float2 offsetScale = float2(1.0, viewSizePixels.x / viewSizePixels.y) / viewSizePixels * source.downsample;
    static const uint frameOffsets[4] = { 0u, 8u, 16u, 32u };
    float2 jittered[4];
    [unroll] for (int j = 0; j < 4; ++j)
    {
        uint3 h = AgesSkyPcg3(uint3(uint2(pixel), AgesSky.view.frame.y + frameOffsets[j]));
        float2 direction = float2(h.xy >> 16u) / 65536.0 * 2.0 - 1.0;
        jittered[j] = volumeUv + normalize(direction) * offsetScale;
    }

    if (upsampling == 1u)
    {
        float4 sum = 0.0;
        [unroll] for (int k = 0; k < 4; ++k)
            sum += AgesSkyCloudLateFogAtUv(source, jittered[k], AgesSkyCloudSampleColor(source, jittered[k]));
        return 0.25 * sum;
    }

    // The remaining modes compare with the scene.
    float2 viewportUv = AgesSkyPixelToViewportUv(pixel);
    float3 originCR, rayDirection;
    AgesSkyCloudViewRay(viewportUv, originCR, rayDirection);
    float distanceKm =
        AgesSkyCloudSceneDistance(viewportUv, AGES_SKY_LOAD_SCENE_DEPTH(int2(pixel)), originCR) * AgesSkyWorldToKm();
    if (distanceKm < AgesSky.clouds.tracing.x * AgesSkyWorldToKm())
        discard; // closer than clouds start: also keeps them off near meshes

    if (upsampling == 2u)
    {
        float4 color = AgesSkyCloudSampleColor(source, volumeUv);
        float frontKm = AgesSkyCloudSampleDepth(source, volumeUv).x;
        if (!(distanceKm > frontKm))
            discard;
        return AgesSkyCloudLateFog(source, volumeUv, frontKm, color);
    }

    if (upsampling == 3u)
    {
        float4 sum = 0.0;
        float count = 0.0;
        [unroll] for (int s = 0; s < 4; ++s)
        {
            float4 color = AgesSkyCloudSampleColor(source, jittered[s]);
            float frontKm = AgesSkyCloudSampleDepth(source, jittered[s]).x;
            if (distanceKm > frontKm)
            {
                sum += AgesSkyCloudLateFog(source, jittered[s], frontKm, color);
                count += 1.0;
            }
        }
        if (!(count > 0.0))
            discard;
        return sum / count;
    }

    // Mode 4: bilateral upsampling.
    uint2 pixelPos = uint2(pixel);
    uint downsample = uint(source.downsample);
    int2 coord = int2(pixelPos / downsample);
    int2 offset = int2(pixelPos.x % downsample == 0u ? -1 : 1, pixelPos.y % downsample == 0u ? -1 : 1);

    int2 coords[4] = {
        max(coord, 0),
        max(coord + int2(offset.x, 0), 0),
        max(coord + offset, 0),
        max(coord + int2(0, offset.y), 0)
    };
    float4 depths[4];
    [unroll] for (int d = 0; d < 4; ++d)
        depths[d] = AGES_SKY_LOAD(AgesSkyCloudDepth, AgesSkyCloudTexel(source, coords[d]));

    float4 result;
    if (!source.minMax)
    {
        result = AgesSkyCloudBilateral(source, volumeUv, coords, depths, float2(offset), distanceKm);
    }
    else
    {
        float4 frontDepths = float4(depths[0].x, depths[1].x, depths[2].x, depths[3].x);
        if (all(frontDepths > distanceKm + 0.001))
            discard;

        // Of the near (z) and far (w) scene depths around, the closest match:
        // near matches read the cloud in front of the near surfaces.
        int2 best = coords[0];
        float bestDepth = depths[0].w;
        float bestDifference = abs(distanceKm - depths[0].w);
        bool front = false;
        float minDepth = 1.0e30;
        float maxDepth = 0.0;
        bool allCloudInFront = true;
        bool allFar = true;
        float disableKm = AgesSky.clouds.reprojection.z; // AGES-AXIS-OK: packed distance
        [unroll] for (int n = 0; n < 4; ++n)
        {
            float closest = depths[n].z; // AGES-AXIS-OK: depth channels
            float furthest = depths[n].w;

            float difference = abs(distanceKm - furthest);
            if (difference < bestDifference)
            {
                best = coords[n];
                bestDepth = furthest;
                bestDifference = difference;
                front = false;
            }
            difference = abs(distanceKm - closest);
            if (difference < bestDifference)
            {
                best = coords[n];
                bestDepth = closest;
                bestDifference = difference;
                front = true;
            }

            minDepth = min(minDepth, min(closest, furthest));
            maxDepth = max(maxDepth, max(closest, furthest));
            allCloudInFront = allCloudInFront && depths[n].x <= closest;
            allFar = allFar && all(depths[n].yzw >= disableKm);
        }

        // Soft where the neighbourhood is far away or the clouds are all in front
        // of a nearly flat scene.
        if ((allCloudInFront && maxDepth - minDepth < 1.0) || (allCloudInFront && allFar))
        {
            float2 uv = (coords[0] + 0.25 + (float2(offset) * 0.5 + 0.5) * 0.5) * source.invBufferSize;
            result = AgesSkyCloudLateFogAtUv(source, uv, AgesSkyCloudSampleColor(source, uv));
        }
        else
        {
            if (front)
                result = AGES_SKY_LOAD(AgesSkyCloudSecondary, AgesSkyCloudTexel(source, best));
            else
                result = AGES_SKY_LOAD(AgesSkyCloudColor, AgesSkyCloudTexel(source, best));
            result = AgesSkyCloudLateFog(source, best * source.invBufferSize, bestDepth, result);
        }
    }
    return result;
}

// AGES-VARIANT AGES_SKY_CLOUD_MIN_AND_MAX_DEPTH=0 AGES_SKY_CLOUD_LOCAL_FOG=1

#endif
