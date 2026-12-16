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
// AGES: one AgesSkyFogAtPosition call site (a loop of one or two evaluations) instead of two inlined copies.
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
    float3 levelCR; // AGES: near the horizon, fade toward the fog of a level ray (cloudHorizonFadeDeg)
    float horizon = AgesSkyCloudHorizonWeight(positionCR, AgesSkyUp(), levelCR);
    uint evaluations = horizon > 0.0 ? 2u : 1u;
    float4 fog = 0.0; // lerp(fog at the cloud, fog of the level ray, horizon)
    [loop] for (uint e = 0u; e < evaluations; ++e)
        fog += (e == 0u ? 1.0 - (evaluations == 2u ? horizon : 0.0) : horizon) *
               AgesSkyFogAtPosition(pixel, e == 0u ? positionCR : levelCR, false);
    return AgesSkyCloudFogOver(cloud, fog, horizon);
}

// AGES: the upsampling modes collect up to four cloud samples and the late fog runs once, in a loop.
// The fog (height, volumetric, local volumes) is large: called from every mode and every unrolled
// sample it was inlined about a dozen times and one variant of this pass took ten minutes to compile.
// Four named slots, not arrays: FXC cannot write an array element at a run-time index.
struct AgesSkyCloudSamples
{
    float4 color0, color1, color2, color3;
    float3 at0, at1, at2, at3; // uv, depth in km
    uint count;
};

void AgesSkyCloudAddSample(inout AgesSkyCloudSamples samples, float2 uv, float depthKm, float4 color)
{
    float3 at = float3(uv, depthKm);
    uint i = samples.count;
    if (i == 0u)      { samples.color0 = color; samples.at0 = at; }
    else if (i == 1u) { samples.color1 = color; samples.at1 = at; }
    else if (i == 2u) { samples.color2 = color; samples.at2 = at; }
    else              { samples.color3 = color; samples.at3 = at; }
    samples.count = min(i + 1u, 4u);
}

// Mode 4 without min/max depth: weight the four texels by how well their scene
// depth matches, and only at depth edges.
void AgesSkyCloudBilateral(AgesSkyCloudSource source, float2 screenUv, int2 coords[4], float4 depths[4],
                           float2 offset, float distanceKm, inout AgesSkyCloudSamples samples)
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
    AgesSkyCloudAddSample(samples, uv, fogDepth, color);
}

// AGES-ENTRY ps
float4 AgesSkyCloudComposePS(float4 position : SV_Position) : SV_Target0
{
    AgesSkyCloudSource source = AgesSkyCloudComposeSource();
    uint upsampling = AgesSky.clouds.render.y;
    float2 pixel = position.xy;
    float2 volumeUv = pixel / source.downsample * source.invBufferSize;

    AgesSkyCloudSamples samples = (AgesSkyCloudSamples)0;
    float scale = 1.0;

    if (upsampling == 0u)
    {
        // Point sample of the furthest layer.
        float4 color = AGES_SKY_LOAD(AgesSkyCloudSecondary,
                                     AgesSkyCloudTexel(source, int2(volumeUv * source.bufferSize)));
        AgesSkyCloudAddSample(samples, volumeUv, AgesSkyCloudSampleDepth(source, volumeUv).x, color);
    }
    else
    {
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
            [unroll] for (int k = 0; k < 4; ++k)
                AgesSkyCloudAddSample(samples, jittered[k], AgesSkyCloudSampleDepth(source, jittered[k]).x,
                                      AgesSkyCloudSampleColor(source, jittered[k]));
            scale = 0.25;
        }
        else
        {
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
                AgesSkyCloudAddSample(samples, volumeUv, frontKm, color);
            }
            else if (upsampling == 3u)
            {
                [unroll] for (int s = 0; s < 4; ++s)
                {
                    float4 color = AgesSkyCloudSampleColor(source, jittered[s]);
                    float frontKm = AgesSkyCloudSampleDepth(source, jittered[s]).x;
                    if (distanceKm > frontKm)
                        AgesSkyCloudAddSample(samples, jittered[s], frontKm, color);
                }
                if (samples.count == 0u)
                    discard;
                scale = 1.0 / float(samples.count);
            }
            else
            {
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

                if (!source.minMax)
                {
                    AgesSkyCloudBilateral(source, volumeUv, coords, depths, float2(offset), distanceKm, samples);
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
                        AgesSkyCloudAddSample(samples, uv, AgesSkyCloudSampleDepth(source, uv).x,
                                              AgesSkyCloudSampleColor(source, uv));
                    }
                    else
                    {
                        float4 result = front ? AGES_SKY_LOAD(AgesSkyCloudSecondary, AgesSkyCloudTexel(source, best))
                                              : AGES_SKY_LOAD(AgesSkyCloudColor, AgesSkyCloudTexel(source, best));
                        AgesSkyCloudAddSample(samples, best * source.invBufferSize, bestDepth, result);
                    }
                }
            }
        }
    }

    // The single late fog call site.
    float4 sum = 0.0;
    [loop] for (uint i = 0u; i < samples.count; ++i)
    {
        float4 color = i == 0u ? samples.color0 : i == 1u ? samples.color1 : i == 2u ? samples.color2 : samples.color3;
        float3 at = i == 0u ? samples.at0 : i == 1u ? samples.at1 : i == 2u ? samples.at2 : samples.at3;
        sum += AgesSkyCloudLateFog(source, at.xy, at.z, color); // AGES-AXIS-OK: at is pixel position (xy) and depth (z), not a world axis
    }
    return sum * scale;
}

// AGES-VARIANT AGES_SKY_CLOUD_MIN_AND_MAX_DEPTH=0 AGES_SKY_CLOUD_LOCAL_FOG=1

#endif
