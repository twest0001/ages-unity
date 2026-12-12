// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapProjection.usf
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapProjectionDirectional.ush
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapProjectionCommon.ush
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapScreenRayTrace.ush
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapProjectionFilter.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Shadow factor of one directional light's clipmap for every pixel
// (1 = lit). Entry point: AgesVsmProjectDirectional. SMRT soft shadows, or a
// single biased sample when the ray count is zero; AGES_VSM_PREFILTERED_DISTANT
// adds the filtered shadows of distant casters. Not ported: PCSS, subsurface,
// hair, first person. Define
// AGES_VSM_SAMPLING_ONLY to take just the shadow lookups, without the kernel
// and what it writes.
#ifndef AGES_VSM_PROJECTION_DIRECTIONAL_HLSL
#define AGES_VSM_PROJECTION_DIRECTIONAL_HLSL

#ifndef AGES_VSM_BIND_PROJECTION
#define AGES_VSM_BIND_PROJECTION
#endif
#ifndef AGES_VSM_BIND_PAGE_TABLE
#define AGES_VSM_BIND_PAGE_TABLE
#endif

#include "../AgesVsmViewConstants.hlsl"
#include "Common/AgesVsmPageAccessCommon.hlsl"
#include "Common/AgesVsmProjectionStructs.hlsl"
#include "SmrtCommon.hlsl"

#ifndef AGES_VSM_HAS_NORMALS
#define AGES_VSM_HAS_NORMALS 0
#endif
#ifndef AGES_VSM_WAVE_OPS
#define AGES_VSM_WAVE_OPS 0
#endif
#ifndef AGES_VSM_PREFILTERED_DISTANT
#define AGES_VSM_PREFILTERED_DISTANT 0
#endif
#if AGES_VSM_PREFILTERED_DISTANT && !defined(AGES_VSM_SAMPLING_ONLY)
#include "Common/AgesVsmFilterable.hlsl"
Texture2D<float> _AgesVsmFilterablePool;
#endif

#define AGES_VSM_MIN_OCCLUDER_DISTANCE 1e-6f
#define AGES_VSM_SCREEN_RAY_SAMPLES 4

AGES_VSM_TEXTURE2DARRAY_UINT(_AgesVsmPhysicalPool);
AGES_VSM_TEXTURE2D_FLOAT(_AgesVsmSceneDepth);
#if AGES_VSM_HAS_NORMALS
AGES_VSM_TEXTURE2D_FLOAT4(_AgesVsmSceneNormals);
// The unnormalised world normal; zero means the pixel has none.
#ifndef AGES_VSM_LOAD_WORLD_NORMAL
#define AGES_VSM_LOAD_WORLD_NORMAL(pixel) (_AgesVsmSceneNormals[pixel].xyz)
#endif
#endif
#ifndef AGES_VSM_SAMPLING_ONLY
AGES_VSM_RWTEXTURE2D_FLOAT(_AgesVsmScreenShadow);
#endif

uint _AgesVsmProjectionVsmId;   // the first clipmap level of the light

// ---- sampling ---------------------------------------------------------------
struct AgesVsmDepthSample
{
    bool   valid;
    float  depth;                   // in the depth range of the level asked for
    AgesVsmHandle handle;           // the level sampled, possibly coarser
    uint2  virtualTexelAddress;
    float2 virtualTexelAddressFloat;
};

// UVs and depths of one clipmap level expressed in the basis of another.
struct AgesVsmClipmapRelativeTransform
{
    float  scale;
    float3 bias;
};

AgesVsmClipmapRelativeTransform AgesVsmCalcClipmapRelativeTransform(AgesVsmHandle handle, int levelOffset)
{
    const AgesVsmProjection a = AgesVsmGetProjection(handle);
    const AgesVsmProjection b = AgesVsmGetProjection(handle.MakeOffset(levelOffset));

    AgesVsmClipmapRelativeTransform result;
    result.scale = levelOffset >= 0 ? rcp(float(1u << uint(levelOffset))) : float(1u << uint(-levelOffset));
    result.bias.xy = 0.25f * (float2(b.clipmapCornerRelativeOffset) - result.scale * float2(a.clipmapCornerRelativeOffset));
    // The relative Z can differ with caching, which pins the depth range of cached levels.
    result.bias.z = b.shadowViewToClip[3][2] - result.scale * a.shadowViewToClip[3][2];
    return result;
}

// The page of a coarser level (offset must be positive) holding a page; integer maths only.
uint2 AgesVsmCalcClipmapOffsetLevelPage(uint2 basePage, AgesVsmHandle handle, uint levelOffset)
{
    const AgesVsmProjection a = AgesVsmGetProjection(handle);
    const AgesVsmProjection b = AgesVsmGetProjection(handle.MakeOffset(int(levelOffset)));
    const int offsetScale = AGES_VSM_LEVEL0_DIM_PAGES >> 2;
    const int2 basePageOffset = offsetScale * a.clipmapCornerRelativeOffset;
    const int2 levelPageOffset = offsetScale * b.clipmapCornerRelativeOffset;
    return uint2((int2(basePage) - basePageOffset + (levelPageOffset << levelOffset)) >> levelOffset);
}

// Samples the level, or the first coarser level with data. UVs are in terms of the given level.
AgesVsmDepthSample AgesVsmSampleClipmap(AgesVsmHandle handle, float2 shadowUv)
{
    AgesVsmDepthSample result;
    result.valid = false;
    result.depth = 0.0f;
    result.handle = handle;
    result.virtualTexelAddress = uint2(0u, 0u);
    result.virtualTexelAddressFloat = float2(0.0f, 0.0f);

    // Rays can leave the level; there is nothing to find outside it.
    if (any(shadowUv < 0.0f) || any(shadowUv >= 1.0f))
        return result;

    const uint2 basePage = uint2(shadowUv * float(AGES_VSM_LEVEL0_DIM_PAGES));
    AgesVsmPhysicalPage page = AgesVsmDecodePageTable(
        _AgesVsmPageTable[AgesVsmCalcPageOffset(handle, 0u, basePage).texelAddress]);
    if (!page.isAnyLodValid)
        return result;

    const uint levelOffset = page.lodOffset;
    AgesVsmClipmapRelativeTransform levelTransform;
    levelTransform.scale = 1.0f;
    levelTransform.bias = float3(0.0f, 0.0f, 0.0f);

    result.virtualTexelAddressFloat = shadowUv * float(AgesVsmCalcLevelDimsTexels(0u));
    result.virtualTexelAddress = uint2(result.virtualTexelAddressFloat);

    AgesVsmHandle sampledHandle = handle;
    if (levelOffset > 0u)
    {
        sampledHandle = handle.MakeOffset(int(levelOffset));
        // The coarser page by integer maths, then clamp into it: float precision
        // at its edges could otherwise miss the mapped page.
        const uint2 vPage = AgesVsmCalcClipmapOffsetLevelPage(basePage, handle, levelOffset);
        const uint2 texelMin = vPage * uint(AGES_VSM_PAGE_SIZE);
        const uint2 texelMax = texelMin + uint(AGES_VSM_PAGE_SIZE - 1);

        levelTransform = AgesVsmCalcClipmapRelativeTransform(handle, int(levelOffset));
        const float2 clipmapUv = shadowUv * levelTransform.scale + levelTransform.bias.xy;

        // The float address stays unclamped for the slope bias.
        result.virtualTexelAddressFloat = clipmapUv * float(AgesVsmCalcLevelDimsTexels(0u));
        result.virtualTexelAddress = clamp(uint2(max(result.virtualTexelAddressFloat, 0.0f)), texelMin, texelMax);

        page = AgesVsmDecodePageTable(_AgesVsmPageTable[AgesVsmCalcPageOffset(sampledHandle, 0u, vPage).texelAddress]);
    }

    if (page.isThisLodValid)
    {
        const uint2 physicalTexel = page.physicalAddress * uint(AGES_VSM_PAGE_SIZE)
            + (result.virtualTexelAddress & uint(AGES_VSM_PAGE_SIZE - 1));
        // Back into the depth range of the level asked for.
        result.depth = (asfloat(_AgesVsmPhysicalPool.Load(uint4(physicalTexel, 0u, 0u))) - levelTransform.bias.z)
                       / levelTransform.scale;
        result.handle = sampledHandle;
        result.valid = true;
    }
    return result;
}

// The most detailed level guaranteed to have a page table entry at the ray origin; invalid outside the clipmap.
AgesVsmHandle AgesVsmGetMappedClipmap(AgesVsmHandle handle, float3 translatedWorld)
{
    const AgesVsmProjection base = AgesVsmGetProjection(handle);
    const float3 toOrigin = AgesVsmRebaseTranslatedWorld(base, translatedWorld, _AgesVsmViewPreViewHigh.xyz, _AgesVsmViewPreViewLow.xyz)
                            - base.clipmapWorldOriginOffset;
    float level = log2(dot(toOrigin, toOrigin)) * 0.5f;
    // The per-level resolution bias of the level it lands in.
    const int biasIndex = max(0, int(level - float(base.clipmapLevel)));
    if (biasIndex < base.clipmapLevelCountRemaining)
        level += AgesVsmGetProjection(handle.MakeOffset(biasIndex)).resolutionLodBias;
    else
        level += base.resolutionLodBias;

    int clipmapIndex = max(0, int(floor(level)) - base.clipmapLevel);
    if (clipmapIndex >= base.clipmapLevelCountRemaining)
        return AgesVsmMakeInvalidHandle();

    const AgesVsmHandle clipmapHandle = handle.MakeOffset(clipmapIndex);
    const AgesVsmProjection projection = AgesVsmGetProjection(clipmapHandle);
    const float3 shadowTranslatedWorld = AgesVsmRebaseTranslatedWorld(projection, translatedWorld,
        _AgesVsmViewPreViewHigh.xyz, _AgesVsmViewPreViewLow.xyz);
    const float2 uv = mul(float4(shadowTranslatedWorld, 1.0f), projection.translatedWorldToShadowUv).xy;
    // Only looking for the best mapped page at the origin.
    const AgesVsmDepthSample originSample = AgesVsmSampleClipmap(clipmapHandle, uv);
    if (originSample.valid && originSample.handle.id > clipmapHandle.id)
        clipmapIndex += int(originSample.handle.id - clipmapHandle.id);

    return handle.MakeOffset(clipmapIndex);
}

float2 AgesVsmComputeDepthSlopeDirectionalUv(AgesVsmProjection projection, float3 worldNormal)
{
    const float4 normalPlaneUv = mul(float4(worldNormal, 0.0f), projection.translatedWorldToShadowUvNormal);
    // Clamped, or degenerate slopes flicker lit pixels.
    return clamp(-normalPlaneUv.xy / normalPlaneUv.z, -0.05f, 0.05f);
}

float AgesVsmComputeOptimalSlopeBiasDirectional(float2 depthSlopeUv, float2 offsetUv)
{
    return 2.0f * max(0.0f, dot(depthSlopeUv, offsetUv));
}

// ---- SMRT over a clipmap ----------------------------------------------------
struct AgesVsmSmrtClipmapRayState
{
    AgesVsmHandle clipmapHandle;
    float3 rayStartUvz;
    float3 rayStepUvz;
    float  extrapolateSlope;
};

AgesVsmSmrtClipmapRayState AgesVsmSmrtClipmapRayInitialize(
    AgesVsmProjection projection, float3 rayOriginShadowTranslatedWorld, float3 rayDir,
    float rayLength, float rayStartOffset, float2 depthSlopeUv, float2 texelOffset, float extrapolateSlope)
{
    const float3 rayStart = rayOriginShadowTranslatedWorld + rayDir * rayStartOffset;

    float3 rayStartUvz = mul(float4(rayStart, 1.0f), projection.translatedWorldToShadowUv).xyz;
    const float3 rayStepUvz = mul(float4(rayDir * rayLength, 0.0f), projection.translatedWorldToShadowUv).xyz;

    // Texel dither hides aliasing. Less the bias the start offset already covers.
    float optimalBias = AgesVsmComputeOptimalSlopeBiasDirectional(depthSlopeUv, texelOffset);
    optimalBias = max(0.0f, optimalBias - abs(rayStartOffset * projection.shadowViewToClip[2][2]));
    rayStartUvz.xy += texelOffset;
    rayStartUvz.z += optimalBias;

    AgesVsmSmrtClipmapRayState result;
    result.clipmapHandle = projection.handle;
    result.rayStartUvz = rayStartUvz;
    result.rayStepUvz = rayStepUvz;
    // Scaled so it does not change with the depth range.
    result.extrapolateSlope = abs(extrapolateSlope * projection.shadowViewToClip[2][2]);
    return result;
}

AgesVsmSmrtSample AgesVsmSmrtFindSample(inout AgesVsmSmrtClipmapRayState rayState, float sampleTime)
{
    const float3 sampleUvz = rayState.rayStartUvz + rayState.rayStepUvz * sampleTime;
    const AgesVsmDepthSample depthSample = AgesVsmSampleClipmap(rayState.clipmapHandle, sampleUvz.xy);

    AgesVsmSmrtSample result;
    result.valid = depthSample.valid;
    result.sampleDepth = depthSample.depth;
    result.referenceDepth = sampleUvz.z;
    result.extrapolateSlope = rayState.extrapolateSlope;
    result.resetExtrapolation = false;
    return result;
}

#define AGES_VSM_SMRT_RAY_STATE AgesVsmSmrtClipmapRayState
#include "SmrtRayCast.hlsl"
#undef AGES_VSM_SMRT_RAY_STATE

float3 AgesVsmGetRandomDirectionalRayDir(float3 lightDirection, float sourceRadius, float2 e)
{
    float3 rayDir = lightDirection;
    const float2 diskUv = AgesVsmUniformSampleDiskConcentric(e) * sourceRadius;
    const float3 dPdu = cross(lightDirection, (abs(lightDirection.x) > 1e-6f) ? float3(1, 0, 0) : float3(0, 1, 0));
    const float3 dPdv = cross(dPdu, lightDirection);
    rayDir += dPdu * diskUv.x + dPdv * diskUv.y;
    return normalize(rayDir);
}

// Fraction of rays that reach the light.
float AgesVsmTraceDirectional(AgesVsmHandle handle, uint2 pixelPos, float3 translatedWorld,
                              float rayStartOffset, float noise, float3 worldNormal)
{
    const AgesVsmSmrtTraceSettings settings = AgesVsmGetSmrtTraceSettingsDirectional();

    // The best resolution mapped level at the ray origin; fully lit outside the clipmap.
    const AgesVsmHandle clipmapHandle = AgesVsmGetMappedClipmap(handle, translatedWorld);
    if (!clipmapHandle.IsValid())
        return 1.0f;

    const AgesVsmProjection base = AgesVsmGetProjection(handle);
    const AgesVsmProjection projection = AgesVsmGetProjection(clipmapHandle);
    const float distanceFromViewOrigin = length(translatedWorld);

    // Varies with depth the way shadow texel density does, so the dither is smooth across level edges.
    const float perLightTexelDitherScale = settings.texelDitherScale * projection.texelDitherScale;
    float ditherScale = 0.0f;
    if (perLightTexelDitherScale > 0.0f)
    {
        ditherScale = ((0.5f / float(AgesVsmCalcLevelDimsTexels(0u))) * perLightTexelDitherScale * distanceFromViewOrigin)
                      / exp2(float(projection.clipmapLevel) - projection.resolutionLodBias);
    }

    const float2 depthSlopeUv = AgesVsmComputeDepthSlopeDirectionalUv(projection, worldNormal);

    // Bounds both how far the shadow map is searched and the widest penumbra.
    const float rayLength = AgesVsmSmrtRayLengthScaleDirectional() * distanceFromViewOrigin;

    const float3 rayOriginShadowTranslatedWorld = AgesVsmRebaseTranslatedWorld(projection, translatedWorld,
        _AgesVsmViewPreViewHigh.xyz, _AgesVsmViewPreViewLow.xyz);

    uint rayMissCount = 0u;
    uint i = 0u;
    const uint maxRayCount = uint(settings.rayCount);
    for (; i < maxRayCount; i++)
    {
        const float4 randomSample = AgesVsmGetRandomSample(pixelPos, _AgesVsmViewLightCounts.w, i, maxRayCount);
        const float3 rayDir = AgesVsmGetRandomDirectionalRayDir(base.lightDirection, base.lightSourceRadius, randomSample.xy);
        const float2 texelOffset = (randomSample.zw - 0.5f) * ditherScale;

        AgesVsmSmrtClipmapRayState rayState = AgesVsmSmrtClipmapRayInitialize(
            projection, rayOriginShadowTranslatedWorld, rayDir, rayLength, rayStartOffset,
            depthSlopeUv, texelOffset, settings.extrapolateMaxSlope);
        const AgesVsmSmrtResult smrtResult = AgesVsmSmrtRayCast(rayState, settings.samplesPerRay, noise);

        if (!smrtResult.validHit)
            ++rayMissCount;

#if AGES_VSM_WAVE_OPS
        if (settings.adaptiveRayCount > 0)
        {
            if (i == 0u)
            {
                if (WaveActiveAllTrue(!smrtResult.validHit))
                    break;      // the whole wave is lit
            }
            else if (i >= uint(settings.adaptiveRayCount))
            {
                if (WaveActiveAllTrue(rayMissCount == 0u))
                    break;      // the whole wave is in the umbra
            }
        }
#endif
    }
    const uint rayCount = min(i + 1u, maxRayCount);
    return float(rayMissCount) / float(rayCount);
}

// One biased depth comparison (hard shadows).
float AgesVsmSampleDirectional(AgesVsmHandle handle, float3 translatedWorld, float rayStartDistance, float3 worldNormal)
{
    const AgesVsmHandle clipmapHandle = AgesVsmGetMappedClipmap(handle, translatedWorld);
    if (!clipmapHandle.IsValid())
        return 1.0f;

    const AgesVsmProjection projection = AgesVsmGetProjection(clipmapHandle);
    const float3 shadowTranslatedWorld = AgesVsmRebaseTranslatedWorld(projection, translatedWorld,
        _AgesVsmViewPreViewHigh.xyz, _AgesVsmViewPreViewLow.xyz);
    const float4 shadowUvz = mul(float4(shadowTranslatedWorld, 1.0f), projection.translatedWorldToShadowUv);

    const AgesVsmDepthSample depthSample = AgesVsmSampleClipmap(clipmapHandle, shadowUvz.xy);
    if (!depthSample.valid)
        return 1.0f;

    // Optimal slope bias for the offset to the centre of the texel sampled (level 0 of its own map).
    const AgesVsmProjection sampled = AgesVsmGetProjection(depthSample.handle);
    const float4 normalPlane = float4(worldNormal, -dot(worldNormal, shadowTranslatedWorld));
    const float4 normalPlaneUv = mul(normalPlane, sampled.translatedWorldToShadowUvNormal);
    const float2 depthSlopeUv = -normalPlaneUv.xy / normalPlaneUv.z;
    const float2 texelCenterOffsetUv = (float2(depthSample.virtualTexelAddress) + 0.5f - depthSample.virtualTexelAddressFloat)
                                       / float(AgesVsmCalcLevelDimsTexels(0u));
    float optimalSlopeBias = 2.0f * max(0.0f, dot(depthSlopeUv, texelCenterOffsetUv));
    optimalSlopeBias = min(optimalSlopeBias, abs(100.0f * sampled.shadowViewToClip[2][2]));
    // Depth scale of the (coarser) level sampled.
    optimalSlopeBias *= float(1u << (depthSample.handle.id - clipmapHandle.id));

    const float rayStartBias = -max(rayStartDistance, 0.0f) * projection.shadowViewToClip[2][2];
    const float biasedDepth = depthSample.depth - optimalSlopeBias - rayStartBias;
    return biasedDepth > shadowUvz.z ? 0.0f : 1.0f;
}

#ifndef AGES_VSM_SAMPLING_ONLY
// ---- receiver ---------------------------------------------------------------
// Screen space ray to step away from the receiver before the shadow map ray.
// Returns the distance at which to start it.
float AgesVsmScreenRayCast(float3 rayOrigin, float3 rayDirection, float rayLength, float dither)
{
    const float4 rayStartH = AgesVsmTranslatedWorldToSvPositionH(rayOrigin);
    const float4 rayEndH = AgesVsmTranslatedWorldToSvPositionH(rayOrigin + rayDirection * rayLength);
    if (rayStartH.w <= 0.0f || rayEndH.w <= 0.0f)
        return rayLength;

    // Pixel x, pixel y, device depth.
    const float3 rayStart = rayStartH.xyz / rayStartH.w;
    const float3 rayStep = rayEndH.xyz / rayEndH.w - rayStart;
    const int2 maxPixel = int2(_AgesVsmViewSize.xy) - 1;

    const float stepSize = 1.0f / float(AGES_VSM_SCREEN_RAY_SAMPLES);
    float sampleTime = (dither - 0.5f) * stepSize + stepSize;

    const float startDepth = _AgesVsmSceneDepth[clamp(int2(rayStart.xy), int2(0, 0), maxPixel)];

    [unroll]
    for (int i = 0; i < AGES_VSM_SCREEN_RAY_SAMPLES; i++)
    {
        const float3 p = rayStart + rayStep * sampleTime;
        const float sceneDepth = _AgesVsmSceneDepth[clamp(int2(p.xy), int2(0, 0), maxPixel)];
        // Exact comparison (point sampled) to skip the start pixel.
        if (sceneDepth != startDepth && p.z < sceneDepth)
        {
            // Behind geometry: back up a little and sample the shadow map from there.
            return rayLength * max(0.0f, sampleTime - 1.5f * stepSize);
        }
        sampleTime += stepSize;
    }
    return rayLength;
}

// Receiver offset along the normal, growing with distance to the camera.
float AgesVsmGetNormalBiasLength(float3 translatedWorld)
{
    const float distanceToCamera = length(translatedWorld);
    const float perDistance = distanceToCamera * _AgesVsmViewBias.y + _AgesVsmViewBias.z;
    // The frame constants carry the configured value; UE uploads a thousandth of it.
    return max(_AgesVsmViewBias.x, AgesVsmNormalBias() * 0.001f * perDistance);
}

// Surface normal from neighbouring depths (the nearer neighbour on each axis).
float3 AgesVsmNormalFromDepth(int2 pixel, float3 center)
{
    const int2 maxPixel = int2(_AgesVsmViewSize.xy) - 1;
    float3 axis[2];
    [unroll]
    for (uint a = 0u; a < 2u; ++a)
    {
        const int2 dir = a == 0u ? int2(1, 0) : int2(0, 1);
        const int2 plus = min(pixel + dir, maxPixel);
        const int2 minus = max(pixel - dir, 0);
        const float zPlus = _AgesVsmSceneDepth[plus];
        const float zMinus = _AgesVsmSceneDepth[minus];
        const float3 toPlus = AgesVsmSvPositionToTranslatedWorld(float2(plus) + 0.5f, zPlus) - center;
        const float3 fromMinus = center - AgesVsmSvPositionToTranslatedWorld(float2(minus) + 0.5f, zMinus);
        const bool usePlus = zMinus <= 0.0f || all(minus == pixel)
            || (zPlus > 0.0f && any(plus != pixel) && dot(toPlus, toPlus) < dot(fromMinus, fromMinus));
        axis[a] = usePlus ? toPlus : fromMinus;
    }
    float3 normal = cross(axis[0], axis[1]);
    const float lengthSq = dot(normal, normal);
    if (!(lengthSq > 0.0f))
        return float3(0.0f, 0.0f, 0.0f);
    normal *= rsqrt(lengthSq);
    // Towards the camera, which is the translated origin.
    return dot(normal, center) > 0.0f ? -normal : normal;
}

#if AGES_VSM_PREFILTERED_DISTANT
// The shadow of casters far towards the light, from one level coarser than the
// pixel's own (SampleVirtualShadowMapDirectionalPrefilteredDistant).
float AgesVsmSamplePrefilteredDistant(AgesVsmHandle handle, float3 translatedWorld)
{
    const AgesVsmProjection base = AgesVsmGetProjection(handle);
    const float3 toOrigin = AgesVsmRebaseTranslatedWorld(base, translatedWorld, _AgesVsmViewPreViewHigh.xyz, _AgesVsmViewPreViewLow.xyz)
                            - base.clipmapWorldOriginOffset;
    const float level = AgesVsmBiasedClipmapLevel(_AgesVsmProjection, handle, base, toOrigin);
    const int clipmapIndex = max(0, int(floor(level)) - base.clipmapLevel) + 1;
    if (clipmapIndex >= base.clipmapLevelCountRemaining)
        return 1.0f;

    const AgesVsmHandle levelHandle = handle.MakeOffset(clipmapIndex);
    const AgesVsmProjection projection = AgesVsmGetProjection(levelHandle);
    const float3 shadowTranslatedWorld = AgesVsmRebaseTranslatedWorld(projection, translatedWorld,
        _AgesVsmViewPreViewHigh.xyz, _AgesVsmViewPreViewLow.xyz);
    const float2 uv = mul(float4(shadowTranslatedWorld, 1.0f), projection.translatedWorldToShadowUv).xy;
    float factor;
    AgesVsmSampleFilterable(_AgesVsmFilterablePool, _AgesVsmPageTable, levelHandle,
                            uv * float(AgesVsmCalcLevelDimsTexels(0u)), factor);
    return factor;
}
#endif

[numthreads(8, 8, 1)]
void AgesVsmProjectDirectional(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const uint2 pixelPos = _AgesVsmViewRect.xy + dispatchThreadId.xy;
    if (any(pixelPos >= _AgesVsmViewRect.xy + uint2(_AgesVsmViewSize.xy)))
        return;

    const float deviceZ = _AgesVsmSceneDepth[pixelPos];
    float shadowFactor = 1.0f;

    // Reversed depth: 0 is the sky.
    if (deviceZ > 0.0f)
    {
        float3 translatedWorld = AgesVsmSvPositionToTranslatedWorld(float2(pixelPos) + 0.5f, deviceZ);
        const float sceneDepth = AgesVsmViewDepth(translatedWorld);

        const AgesVsmHandle handle = AgesVsmMakeHandle(_AgesVsmProjectionVsmId);
        const AgesVsmProjection light = AgesVsmGetProjection(handle);
        const float3 lightDirection = light.lightDirection;     // towards the light

        float3 worldNormal = float3(0.0f, 0.0f, 0.0f);
        bool hasShadingNormal = false;
#if AGES_VSM_HAS_NORMALS
        worldNormal = AGES_VSM_LOAD_WORLD_NORMAL(pixelPos);
        const float normalLengthSq = dot(worldNormal, worldNormal);
        hasShadingNormal = normalLengthSq > 0.01f;
        if (hasShadingNormal)
            worldNormal *= rsqrt(normalLengthSq);
#endif
        if (!hasShadingNormal)
            worldNormal = AgesVsmNormalFromDepth(int2(pixelPos), translatedWorld);

        // Surfaces facing away are dark from their shading already. Only a real
        // shading normal may cull.
        const float sinAlpha = max(abs(light.lightSourceRadius), 0.1f);
        const bool backface = hasShadingNormal && _AgesVsmViewMarking.z > 0.0f
                              && dot(worldNormal, lightDirection) < -sinAlpha;
        // Filtered distant casters first: where they leave no light, no rays are needed.
        float distantFactor = 1.0f;
#if AGES_VSM_PREFILTERED_DISTANT
        if (!backface)
            distantFactor = AgesVsmSamplePrefilteredDistant(handle,
                translatedWorld + worldNormal * AgesVsmGetNormalBiasLength(translatedWorld));
        if (distantFactor <= 0.0001f)
            shadowFactor = 0.0f;
#endif
        if (!backface && distantFactor > 0.0001f)
        {
            translatedWorld += worldNormal * AgesVsmGetNormalBiasLength(translatedWorld);

            const float depthScale = _AgesVsmViewBias.y > 0.0f ? sceneDepth : 1.0f;
            const float screenRayLength = AgesVsmScreenRayLength() * depthScale * _AgesVsmViewBias.w;
            const float noise = AgesVsmInterleavedGradientNoise(float2(pixelPos), float(_AgesVsmViewLightCounts.w % 8u));

            float rayStartOffset = screenRayLength;
            if (screenRayLength > 0.0f)
                rayStartOffset = AgesVsmScreenRayCast(translatedWorld, lightDirection, screenRayLength, noise);

            if (AgesVsmSmrtRayCountDirectional() > 0)
                shadowFactor = AgesVsmTraceDirectional(handle, pixelPos, translatedWorld, rayStartOffset, noise, worldNormal);
            else
                shadowFactor = AgesVsmSampleDirectional(handle, translatedWorld, rayStartOffset, worldNormal);

            // A little dither against banding in the penumbra.
            const float noiseScale = 1.0f / 15.0f;
            if (shadowFactor > noiseScale / 4.0f && shadowFactor < 1.0f)
                shadowFactor = saturate(shadowFactor + (noise - 0.5f) * noiseScale);
            shadowFactor *= distantFactor;
        }
    }

    _AgesVsmScreenShadow[pixelPos] = shadowFactor;
}
#endif // AGES_VSM_SAMPLING_ONLY

#endif // AGES_VSM_PROJECTION_DIRECTIONAL_HLSL
