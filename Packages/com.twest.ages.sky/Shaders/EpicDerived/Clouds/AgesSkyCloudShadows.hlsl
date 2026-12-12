// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VolumetricCloud.usf (shadow MainPS, MainShadowFilterCS,
//             MainShadowTemporalProcessCS);
//           Engine/Shaders/Private/MonteCarlo.ush (UniformSampleHemisphere)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: the shadow trace is a compute kernel; the AGES cloud model; camera-
// relative host positions and our uv convention (ndc * 0.5 + 0.5); a half
// resolution trace samples the exact texel the temporal pass writes; the
// previous frame's light matrices, position, direction, anchor and camera are
// kept in a GPU buffer written by the store kernels, so history survives camera
// motion without CPU bookkeeping.
//
// Texels: r front depth km, g mean grey extinction 1/m, b max grey optical depth.
//
// Per light i, each frame:
//   AgesSkyCloudShadowTrace<i>CS     over clouds.shadow_map_tracing_size[i]
//   only when clouds.shadow_map_tracing_size[i] != shadow_map_size[i] (temporal):
//     AgesSkyCloudShadowTemporal<i>CS  over shadow_map_size[i]; Source = the trace,
//                                      History = last frame's output, State = buffer i
//     AgesSkyCloudShadowStore<i>CS     1 group; StateUav = buffer i (8 float4, zeroed
//                                      at creation and on a camera cut)
//   then, per spatial filter iteration, AgesSkyCloudShadowFilterCS into a texture
//   half the size.
// Sky occlusion: AgesSkyCloudSkyAoTraceCS, then AgesSkyCloudSkyAoFilterCS (same size).

#ifndef AGES_SKY_CLOUD_SHADOWS_HLSL
#define AGES_SKY_CLOUD_SHADOWS_HLSL

#include "../../../ShaderLibrary/Clouds/ages_sky_cloud_model.hlsl"
#include "AgesSkyCloudLayer.hlsl"

// Aperture of the sky occlusion filter: the cosine range of the sampled cone.
#define AGES_SKY_CLOUD_AO_APERTURE_MUL 0.05
#define AGES_SKY_CLOUD_AO_APERTURE_ADD 0.95

// ---- trace -------------------------------------------------------------------------

struct AgesSkyCloudShadowTraceContext
{
    float4x4 clipToCr;
    float3 direction;     // light travel direction
    float farDepthKm;
    float strength;
    float depthBiasKm;
    float sampleCount;
};

// Returns through ages_result so the function has one return.
void AgesSkyCloudTraceShadowBody(float2 uv, AgesSkyCloudShadowTraceContext context, inout float4 ages_result)
{
    AgesSkyCloudLayer layer = AgesSkyCloudGetLayer();
    float worldToKm = AgesSkyWorldToKm();
    float kmToWorld = AgesSkyKmToWorld();

    // Start on the near plane (reversed depth).
    float4 homogeneous = mul(context.clipToCr, float4(uv * 2.0 - 1.0, 1.0, 1.0));
    float3 nearPos = homogeneous.xyz / homogeneous.w;
    float3 originKm = (nearPos - layer.centerCR) * worldToKm;

    float2 tTop2 = 0.0;
    float2 tBottom2 = 0.0;
    float tMin = 0.0, tMax = 0.0;
    if (!layer.enabled || !AgesSkyCloudRaySphere(originKm, context.direction, layer.topRadius * worldToKm, tTop2))
        { ages_result = float4(context.farDepthKm, 0.0, 0.0, 0.0); return; }
    if (AgesSkyCloudRaySphere(originKm, context.direction, layer.bottomRadius * worldToKm, tBottom2))
    {
        float tempTop = all(tTop2 > 0.0) ? min(tTop2.x, tTop2.y) : max(tTop2.x, tTop2.y);
        float tempBottom = all(tBottom2 > 0.0) ? min(tBottom2.x, tBottom2.y) : max(tBottom2.x, tBottom2.y);
        if (!all(tBottom2 > 0.0))
            { ages_result = 0.0; return; } // under the layer: no shadow to evaluate
        tempTop = max(0.0, min(tTop2.x, tTop2.y));
        tMin = min(tempBottom, tempTop);
        tMax = max(tempBottom, tempTop);
    }
    else
    {
        tMin = tTop2.x;
        tMax = tTop2.y;
    }
    tMin = max(0.0, tMin) * kmToWorld;
    tMax = max(0.0, tMax) * kmToWorld;
    float3 entryPos = nearPos + context.direction * tMin;

    AgesSkyCloudModelParams model = AgesSkyCloudParams();
    float3 extinctionSum = 0.0;
    float mediumSamples = 0.0;
    float3 maxOpticalDepth = 0.0;
    float defaultFarDepth = context.farDepthKm * kmToWorld;
    float nearDepth = defaultFarDepth;

    float traceLength = tMax - tMin;
    float stepCount = max(context.sampleCount, 1.0);
    float dtMeters = traceLength * AgesSkyWorldToMeters() / stepCount;
    uint samples = uint(min(ceil(stepCount - 0.5), 4096.0));
    [loop] for (uint i = 0u; i < samples; ++i)
    {
        float t = traceLength * ((i + 0.5) / stepCount);
        float3 samplePos = entryPos + context.direction * t;
        float altitude;
        float heightFraction = AgesSkyCloudHeightFraction(layer, samplePos, altitude);
        AgesSkyCloudMedium medium = AgesSkyCloudSample(samplePos, heightFraction, model);
        if (medium.conservativeDensity <= 0.0)
            continue;

        float3 extinction = clamp(medium.extinction, 0.0, 65000.0);
        bool present = any(extinction > 0.0);
        nearDepth = present ? min(nearDepth, t) : nearDepth;
        extinctionSum += extinction;
        maxOpticalDepth += extinction * dtMeters;
        mediumSamples += present ? 1.0 : 0.0;
    }

    // Front depth, and the mean extinction behind it; strength scales both.
    float meanGreyExtinction = context.strength * dot(extinctionSum / max(1.0, mediumSamples), 1.0 / 3.0);
    float maxGreyOpticalDepth = context.strength * dot(maxOpticalDepth, 1.0 / 3.0);
    bool noHit = nearDepth == defaultFarDepth;
    float frontDepthKm = noHit ? tMax * worldToKm : (tMin + nearDepth) * worldToKm;
    { ages_result = float4(max(0.0, frontDepthKm + context.depthBiasKm), meanGreyExtinction, maxGreyOpticalDepth, 0.0); return; }
}

float4 AgesSkyCloudTraceShadow(float2 uv, AgesSkyCloudShadowTraceContext context)
{
    float4 ages_result = (float4)0;
    AgesSkyCloudTraceShadowBody(uv, context, ages_result);
    return ages_result;
}

void AgesSkyCloudShadowTrace(uint2 pixel, uint lightIndex)
{
    float4 size = AgesSky.clouds.shadow_map_tracing_size[lightIndex];
    if (any(float2(pixel) >= size.xy))
        return;
    float4 scaleOffset = AgesSky.clouds.shadow_map_tracing_scale_offset[lightIndex];
    float2 uv = (pixel * scaleOffset.xy + scaleOffset.zw + 0.5) * AgesSky.clouds.shadow_map_size[lightIndex].zw;

    float4 params = AgesSky.clouds.shadow_map_params[lightIndex];
    AgesSkyCloudShadowTraceContext context;
    context.clipToCr = AgesSky.clouds.shadow_map_light_clip_to_cr[lightIndex];
    context.direction = AgesSky.clouds.shadow_map_light_dir[lightIndex].xyz;
    context.farDepthKm = params.x;
    context.strength = params.y;
    context.depthBiasKm = params.z; // AGES-AXIS-OK: packed depth bias
    context.sampleCount = params.w;
    AgesSkyCloudShadowUav[pixel] = AgesSkyCloudTraceShadow(uv, context);
}

[numthreads(8, 8, 1)]
void AgesSkyCloudShadowTrace0CS(uint3 id : SV_DispatchThreadID)
{
    AgesSkyCloudShadowTrace(id.xy, 0u);
}

[numthreads(8, 8, 1)]
void AgesSkyCloudShadowTrace1CS(uint3 id : SV_DispatchThreadID)
{
    AgesSkyCloudShadowTrace(id.xy, 1u);
}

[numthreads(8, 8, 1)]
void AgesSkyCloudSkyAoTraceCS(uint3 id : SV_DispatchThreadID)
{
    float4 size = AgesSky.clouds.sky_ao_size;
    if (any(float2(id.xy) >= size.xy))
        return;

    AgesSkyCloudShadowTraceContext context;
    context.clipToCr = AgesSky.clouds.sky_ao_clip_to_cr;
    context.direction = AgesSky.clouds.sky_ao_trace_dir.xyz;
    context.farDepthKm = AgesSky.clouds.sky_ao.x;
    context.strength = AgesSky.clouds.sky_ao.y;
    context.depthBiasKm = 0.0;
    context.sampleCount = AgesSky.clouds.sky_ao.z; // AGES-AXIS-OK: packed sample count
    AgesSkyCloudShadowUav[id.xy] = AgesSkyCloudTraceShadow((id.xy + 0.5) * size.zw, context);
}

// ---- spatial filters -----------------------------------------------------------------

// Output half the size of the source.
[numthreads(8, 8, 1)]
void AgesSkyCloudShadowFilterCS(uint3 id : SV_DispatchThreadID)
{
    uint2 size;
    AgesSkyCloudShadowUav.GetDimensions(size.x, size.y);
    if (any(id.xy >= size))
        return;

    int2 coord = int2(id.xy) * 2;
    float3 data0 = AGES_SKY_LOAD(AgesSkyCloudShadowSource, int3(coord, 0)).rgb;
    float3 data1 = AGES_SKY_LOAD(AgesSkyCloudShadowSource, int3(coord + int2(1, 0), 0)).rgb;
    float3 data2 = AGES_SKY_LOAD(AgesSkyCloudShadowSource, int3(coord + int2(1, 1), 0)).rgb;
    float3 data3 = AGES_SKY_LOAD(AgesSkyCloudShadowSource, int3(coord + int2(0, 1), 0)).rgb;

    // Filtered front depth (the sum less the mean distance to it, as the original).
    float sum = data0.r + data1.r + data2.r + data3.r;
    float deviation = (abs(data0.r - sum) + abs(data1.r - sum) + abs(data2.r - sum) + abs(data3.r - sum)) * 0.25;

    float3 result;
    result.r = sum - deviation;
    result.gb = (data0.gb + data1.gb + data2.gb + data3.gb) * 0.25;
    AgesSkyCloudShadowUav[id.xy] = float4(result, 0.0);
}

// Occlusion of the sky seen from the ground: integrates the map over a cone.
[numthreads(8, 8, 1)]
void AgesSkyCloudSkyAoFilterCS(uint3 id : SV_DispatchThreadID)
{
    uint2 size;
    AgesSkyCloudShadowUav.GetDimensions(size.x, size.y);
    if (any(id.xy >= size))
        return;
    float2 invSize = 1.0 / size;
    float2 centerUv = (id.xy + 0.5) * invSize;

    AgesSkyCloudLayer layer = AgesSkyCloudGetLayer();
    float layerStartHeight = layer.bottomRadius - layer.planetRadius; // host units
    // Texel size as the original defines it: the occlusion extent over the size,
    // which is half the map's half width over its resolution.
    float4x4 clipToCr = AgesSky.clouds.sky_ao_clip_to_cr;
    float2 texelWorldSize = 0.5 * length(float3(clipToCr._m00, clipToCr._m10, clipToCr._m20)) * invSize;

    float depthSum = 0.0;
    float extinctionSum = 0.0;
    float transmittanceSum = 0.0;
    const float sampleMax = 4.0;
    [unroll] for (uint u = 0u; u < 4u; ++u)
    {
        [unroll] for (uint v = 0u; v < 4u; ++v)
        {
            float zetaU = (u + 0.5) / sampleMax;
            float zetaV = AGES_SKY_CLOUD_AO_APERTURE_ADD +
                          AGES_SKY_CLOUD_AO_APERTURE_MUL * ((v + 0.5) / sampleMax);

            // Uniform hemisphere sample.
            float phi = 2.0 * AGES_SKY_PI * zetaU;
            float cosTheta = zetaV;
            float sinTheta = sqrt(max(0.0, 1.0 - cosTheta * cosTheta));
            float3 sampleDir = float3(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta);

            float2 worldOffset = sampleDir.xy * layerStartHeight / max(0.0000001, sampleDir.z); // AGES-AXIS-OK: map space
            float2 uvOffset = worldOffset / max(texelWorldSize, 1.0e-6) * invSize;

            float3 data = AGES_SKY_SAMPLE_LEVEL(AgesSkyCloudShadowSource, AgesSkyLinearClampSampler,
                                                centerUv + uvOffset, 0.0).rgb;
            depthSum += data.r;
            extinctionSum += data.g;
            transmittanceSum += exp(-data.b);
        }
    }

    const float sampleCount = sampleMax * sampleMax;
    float3 result;
    result.r = depthSum / sampleCount;
    result.g = extinctionSum / sampleCount;
    // Visibility is what matters over the hemisphere, so transmittance is averaged.
    result.b = transmittanceSum > 0.0 ? -log(transmittanceSum / sampleCount) : 100.0;
    AgesSkyCloudShadowUav[id.xy] = float4(result, 0.0);
}

// ---- temporal filter -------------------------------------------------------------------

// State buffer: 0..3 cr-to-light-clip rows, 4 light position (w 1 = valid),
// 5 light direction, 6 anchor in world space, 7 camera position.
void AgesSkyCloudShadowTemporal(uint2 coord, uint lightIndex)
{
    float4 size = AgesSky.clouds.shadow_map_size[lightIndex];
    if (any(float2(coord) >= size.xy))
        return;

    float4 scaleOffset = AgesSky.clouds.shadow_map_tracing_scale_offset[lightIndex];
    int2 scale = max(int2(scaleOffset.xy), 1);
    int2 tracedCoord = int2(uint2(coord) / uint2(scale));
    int2 newDataCoord = tracedCoord * scale + int2(scaleOffset.zw);
    float3 current = AGES_SKY_LOAD(AgesSkyCloudShadowSource, int3(tracedCoord, 0)).rgb;
    float3 filtered = current;

    float3 direction = AgesSky.clouds.shadow_map_light_dir[lightIndex].xyz;
    // The configured new-sample weight, and the cosine of the light rotation
    // beyond which history is cut.
    float newWeight = AgesSky.clouds.shadow_map_light_dir[lightIndex].w;
    float cutCos = AgesSky.clouds.shadow_map_light_pos[lightIndex].w;

    float4 previousPos = AgesSkyCloudShadowState[4];
    float3 previousDir = AgesSkyCloudShadowState[5].xyz;
    if (previousPos.w == 1.0 && dot(previousDir, direction) >= cutCos)
    {
        float2 uv = (coord + 0.5) * size.zw;
        float4 homogeneous = mul(AgesSky.clouds.shadow_map_light_clip_to_cr[lightIndex],
                                 float4(uv * 2.0 - 1.0, 0.0, 1.0));
        float3 positionCR = homogeneous.xyz / homogeneous.w;

        // Into last frame's camera-relative space.
        float3 cameraDelta = AgesSkyCameraPosition() - AgesSkyCloudShadowState[7].xyz;
        float4x4 previousCrToClip = float4x4(AgesSkyCloudShadowState[0], AgesSkyCloudShadowState[1],
                                             AgesSkyCloudShadowState[2], AgesSkyCloudShadowState[3]);
        float4 previousClip = mul(previousCrToClip, float4(positionCR + cameraDelta, 1.0));
        previousClip.xy /= previousClip.w;
        float2 previousUv = previousClip.xy * 0.5 + 0.5;

        float3 previous = AGES_SKY_SAMPLE_LEVEL(AgesSkyCloudShadowHistory, AgesSkyLinearClampSampler,
                                                previousUv, 0.0).rgb;

        // Only when the map moved on the planet: re-base the stored front depth.
        // (Light rotation alone is left to the filter, which smooths it.)
        float3 anchorWorld = AgesSky.clouds.shadow_map_anchor_pos[lightIndex].xyz + AgesSkyCameraPosition();
        if (length(anchorWorld - AgesSkyCloudShadowState[6].xyz) > 0.01 * AgesSkyKmToWorld())
        {
            float3 point_ = previousPos.xyz + previousDir * (previous.r * AgesSkyKmToWorld());
            float3 currentLightPos = AgesSky.clouds.shadow_map_light_pos[lightIndex].xyz + cameraDelta;
            previous.r = dot(point_ - currentLightPos, direction) * AgesSkyWorldToKm();
        }

        if (all(newDataCoord == int2(coord)))
        {
            filtered = previous + newWeight * (current - previous);
            filtered.r = current.r; // depth is not filtered: it would not converge
        }
        else
        {
            filtered = previous;
        }
    }

    AgesSkyCloudShadowUav[coord] = float4(max(0.0, filtered), 0.0);
}

void AgesSkyCloudShadowStore(uint lightIndex)
{
    float4x4 crToClip = AgesSky.clouds.shadow_map_cr_to_light_clip[lightIndex];
    [unroll] for (uint row = 0u; row < 4u; ++row)
        AgesSkyCloudShadowStateUav[row] = crToClip[row];
    AgesSkyCloudShadowStateUav[4] = float4(AgesSky.clouds.shadow_map_light_pos[lightIndex].xyz,
                                           AgesSky.clouds.shadow_map_params[lightIndex].y > 0.0 ? 1.0 : 0.0);
    AgesSkyCloudShadowStateUav[5] = float4(AgesSky.clouds.shadow_map_light_dir[lightIndex].xyz, 0.0);
    AgesSkyCloudShadowStateUav[6] =
        float4(AgesSky.clouds.shadow_map_anchor_pos[lightIndex].xyz + AgesSkyCameraPosition(), 0.0);
    AgesSkyCloudShadowStateUav[7] = float4(AgesSkyCameraPosition(), 0.0);
}

[numthreads(8, 8, 1)]
void AgesSkyCloudShadowTemporal0CS(uint3 id : SV_DispatchThreadID)
{
    AgesSkyCloudShadowTemporal(id.xy, 0u);
}

[numthreads(8, 8, 1)]
void AgesSkyCloudShadowTemporal1CS(uint3 id : SV_DispatchThreadID)
{
    AgesSkyCloudShadowTemporal(id.xy, 1u);
}

[numthreads(1, 1, 1)]
void AgesSkyCloudShadowStore0CS()
{
    AgesSkyCloudShadowStore(0u);
}

[numthreads(1, 1, 1)]
void AgesSkyCloudShadowStore1CS()
{
    AgesSkyCloudShadowStore(1u);
}

#endif
