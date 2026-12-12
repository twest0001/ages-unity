// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapPageMarking.usf
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapPageMarking.ush
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapProjectionCommon.ush
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapProjectionDirectional.ush
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapProjectionSpot.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Page marking: which pages are needed to shadow what the camera sees, plus the
// coarse pages kept for everything else. Entry points: AgesVsmMarkCoarsePages
// (run first), AgesVsmGeneratePageFlagsFromPixels.
// With AGES_VSM_RECEIVER_MASK, lights that use receiver masks also get the part
// of each page their receivers are in. Not ported: water, translucency, hair,
// first person, depth of field bias. Local lights are walked from a plain id
// list until a light grid exists.
#ifndef AGES_VSM_PAGE_MARKING_HLSL
#define AGES_VSM_PAGE_MARKING_HLSL

#ifndef AGES_VSM_BIND_PROJECTION
#define AGES_VSM_BIND_PROJECTION
#endif

#include "../AgesVsmViewConstants.hlsl"
#include "Common/AgesVsmPageAccessCommon.hlsl"
#include "Common/AgesVsmProjectionStructs.hlsl"
#include "Common/AgesVsmReceiverMask.hlsl"
#include "Common/AgesVsmFootprint.hlsl"

#ifndef AGES_VSM_HAS_NORMALS
#define AGES_VSM_HAS_NORMALS 0
#endif

#define AGES_VSM_DEFAULT_CS_GROUP_X 256
#define AGES_VSM_MARKING_TILE_SIZE_XY 8

AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmPageRequestFlags);
AGES_VSM_TEXTURE2D_FLOAT(_AgesVsmSceneDepth);
#if AGES_VSM_HAS_NORMALS
AGES_VSM_TEXTURE2D_FLOAT4(_AgesVsmSceneNormals);
// The unnormalised world normal; zero means the pixel has none.
#ifndef AGES_VSM_LOAD_WORLD_NORMAL
#define AGES_VSM_LOAD_WORLD_NORMAL(pixel) (_AgesVsmSceneNormals[pixel].xyz)
#endif
#endif
AGES_VSM_BUFFER(uint, _AgesVsmDirectionalLightIds);     // first clipmap level of each
AGES_VSM_BUFFER(uint, _AgesVsmLocalLightIds);           // first map of each non-distant local light

float3 AgesVsmViewToShadowTranslated(AgesVsmProjection projection, float3 translatedWorld)
{
    return AgesVsmRebaseTranslatedWorld(projection, translatedWorld, _AgesVsmViewPreViewHigh.xyz, _AgesVsmViewPreViewLow.xyz);
}

// Absolute clipmap level wanted at a position; may be negative.
int AgesVsmGetBiasedClipmapLevel(AgesVsmProjection base, float3 translatedWorld, float extraBias)
{
    const float3 toOrigin = AgesVsmViewToShadowTranslated(base, translatedWorld) - base.clipmapWorldOriginOffset;
    const float level = log2(dot(toOrigin, toOrigin)) * 0.5f;
    return int(floor(level + base.resolutionLodBias + AgesVsmGlobalResolutionLodBias() + extraBias));
}

void AgesVsmMarkPageAddress(AgesVsmPageOffset pageOffset, uint flags)
{
    _AgesVsmPageRequestFlags[pageOffset.GetResourceAddress()] = flags;
}

#if AGES_VSM_RECEIVER_MASK
AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmReceiverMaskOut);

// For pages wanted as a whole.
void AgesVsmMarkFullPageReceiverMask(AgesVsmPageOffset pageOffset)
{
    const uint2 address = pageOffset.GetResourceAddress() * 2u;
    _AgesVsmReceiverMaskOut[address + uint2(0u, 0u)] = 0xFFFFu;
    _AgesVsmReceiverMaskOut[address + uint2(1u, 0u)] = 0xFFFFu;
    _AgesVsmReceiverMaskOut[address + uint2(0u, 1u)] = 0xFFFFu;
    _AgesVsmReceiverMaskOut[address + uint2(1u, 1u)] = 0xFFFFu;
}
#endif

void AgesVsmMarkCoarsePage(AgesVsmProjection projection, AgesVsmPageOffset pageOffset, uint flags)
{
    AgesVsmMarkPageAddress(pageOffset, flags);
#if AGES_VSM_RECEIVER_MASK
    if (projection.useReceiverMask)
        AgesVsmMarkFullPageReceiverMask(pageOffset);
#endif
}

void AgesVsmMarkPage(AgesVsmHandle handle, uint mipLevel, float3 translatedWorld, bool usePageDilation, float2 pageDilationOffset)
{
    const AgesVsmProjection projection = AgesVsmGetProjection(handle);

    const float3 shadowTranslatedWorld = AgesVsmViewToShadowTranslated(projection, translatedWorld);
    float4 shadowUvz = mul(float4(shadowTranslatedWorld, 1.0f), projection.translatedWorldToShadowUv);
    shadowUvz.xyz /= shadowUvz.w;

    const bool inClip = shadowUvz.w > 0.0f &&
        all(shadowUvz.xyz <= shadowUvz.www) &&
        all(shadowUvz.xyz >= float3(-shadowUvz.ww, 0.0f));
    if (!inClip)
        return;

    // Pages marked from pixels are not coarse and want all geometry.
    const uint flags = AGES_VSM_FLAG_ALLOCATED | AGES_VSM_FLAG_DETAIL_GEOMETRY | AGES_VSM_FLAG_PRIMARY_REQUEST;

    const uint levelTexels = AgesVsmCalcLevelDimsTexels(mipLevel);
    const uint maxVirtualAddress = levelTexels - 1u;
    const float2 virtualAddressFloat = shadowUvz.xy * float(levelTexels);
    const uint2 virtualAddress = clamp(uint2(max(virtualAddressFloat, 0.0f)), 0u, maxVirtualAddress);
    const uint2 pageAddress = virtualAddress >> AGES_VSM_LOG2_PAGE_SIZE;
    const AgesVsmPageOffset pageOffset = AgesVsmCalcPageOffset(handle, mipLevel, pageAddress);
    AgesVsmMarkPageAddress(pageOffset, flags);
#if AGES_VSM_RECEIVER_MASK
    // Dilated pages get no mask: no receiver is in them.
    if (projection.useReceiverMask)
        InterlockedOr(_AgesVsmReceiverMaskOut[AgesVsmReceiverMaskWord(pageOffset.GetResourceAddress() * 2u, virtualAddress)],
                      AgesVsmReceiverMaskBit(virtualAddress));
#endif

    // A zero dilation border implies a zero offset.
    if (usePageDilation)
    {
        const uint maxPageAddress = maxVirtualAddress >> AGES_VSM_LOG2_PAGE_SIZE;
        const float2 pageAddressFloat = virtualAddressFloat / float(AGES_VSM_PAGE_SIZE);
        const uint2 pageAddress2 = clamp(uint2(max(pageAddressFloat + pageDilationOffset, 0.0f)), 0u, maxPageAddress);
        AgesVsmPageOffset pageOffset2 = AgesVsmCalcPageOffset(handle, mipLevel, pageAddress2);
        if (pageOffset2.GetPacked() != pageOffset.GetPacked())
            AgesVsmMarkPageAddress(pageOffset2, flags);
        const uint2 pageAddress3 = clamp(uint2(max(pageAddressFloat - pageDilationOffset, 0.0f)), 0u, maxPageAddress);
        AgesVsmPageOffset pageOffset3 = AgesVsmCalcPageOffset(handle, mipLevel, pageAddress3);
        if (pageOffset3.GetPacked() != pageOffset.GetPacked())
            AgesVsmMarkPageAddress(pageOffset3, flags);
    }
}

void AgesVsmMarkPageDirectional(AgesVsmHandle handle, float3 translatedWorld, bool usePageDilation, float2 pageDilationOffset)
{
    const AgesVsmProjection projection = AgesVsmGetProjection(handle);
    const int clipmapLevel = AgesVsmGetBiasedClipmapLevel(projection, translatedWorld, 0.0f);
    const int clipmapIndex = max(0, clipmapLevel - projection.clipmapLevel);
    if (clipmapIndex < projection.clipmapLevelCountRemaining)
        AgesVsmMarkPage(handle.MakeOffset(clipmapIndex), 0u, translatedWorld, usePageDilation, pageDilationOffset);
}

void AgesVsmMarkPageLocal(AgesVsmHandle handle, float3 translatedWorld, float sceneDepth, float3 worldNormal,
                          bool backfaceCull, bool usePageDilation, float2 pageDilationOffset)
{
    AgesVsmProjection projection = AgesVsmGetProjection(handle);
    // The light is the origin of its own translated world.
    float3 shadowTranslatedWorld = AgesVsmViewToShadowTranslated(projection, translatedWorld);
    const float distanceSq = dot(shadowTranslatedWorld, shadowTranslatedWorld);
    if (distanceSq > projection.lightRadius * projection.lightRadius)
        return;

    if (backfaceCull)
    {
        const float falloff = rcp(distanceSq + 1.0f);
        const float sinAlpha = sqrt(saturate(projection.lightSourceRadius * projection.lightSourceRadius * falloff));
        if (dot(worldNormal, -shadowTranslatedWorld * rsqrt(distanceSq)) < -sinAlpha)
            return;
    }

    if (projection.lightType == AGES_VSM_LIGHT_TYPE_POINT)
    {
        handle = handle.MakeOffset(int(AgesVsmCubeFace(shadowTranslatedWorld)));
        projection = AgesVsmGetProjection(handle);
        shadowTranslatedWorld = AgesVsmViewToShadowTranslated(projection, translatedWorld);
    }

    const float footprint = AgesVsmCalcPixelFootprintLocal(projection, shadowTranslatedWorld, sceneDepth);
    const uint mipLevel = AgesVsmGetMipLevelLocal(footprint, AgesVsmMipModeLocal(), projection.resolutionLodBias,
                                                  AgesVsmGlobalResolutionLodBias(), 0.0f);
    AgesVsmMarkPage(handle, mipLevel, translatedWorld, usePageDilation, pageDilationOffset);
}

[numthreads(AGES_VSM_MARKING_TILE_SIZE_XY, AGES_VSM_MARKING_TILE_SIZE_XY, 1)]
void AgesVsmGeneratePageFlagsFromPixels(uint groupIndex : SV_GroupIndex, uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const uint2 pixelPos = _AgesVsmViewRect.xy + dispatchThreadId.xy * _AgesVsmViewRect.zw;
    if (any(pixelPos >= _AgesVsmViewRect.xy + uint2(_AgesVsmViewSize.xy)))
        return;

    const float deviceZ = _AgesVsmSceneDepth[pixelPos];
    // Reversed depth: 0 is the far plane, which is the sky.
    if (deviceZ <= 0.0f)
        return;

    const float3 translatedWorld = AgesVsmSvPositionToTranslatedWorld(float2(pixelPos) + 0.5f, deviceZ);
    const float sceneDepth = AgesVsmViewDepth(translatedWorld);

#if AGES_VSM_HAS_NORMALS
    float3 worldNormal = AGES_VSM_LOAD_WORLD_NORMAL(pixelPos);
    // Some pixels write depth but no normal (zero): they are never backface culled.
    const float normalLengthSq = dot(worldNormal, worldNormal);
    const bool hasNormal = normalLengthSq > 0.01f;
    worldNormal = hasNormal ? worldNormal * rsqrt(normalLengthSq) : float3(0.0f, 0.0f, 0.0f);
    const bool backfaceCull = _AgesVsmViewMarking.z > 0.0f && hasNormal;
#else
    const float3 worldNormal = float3(0.0f, 0.0f, 0.0f);
    const bool backfaceCull = false;
#endif

    // Only pages near an edge need the neighbour; one diagonal, alternating per thread, is enough.
    const float2 pageDilationDither = float2(
        (groupIndex & 1u) != 0u ? 1.0f : -1.0f,
        (groupIndex & 2u) != 0u ? 1.0f : -1.0f);

    // Directional lights
    {
        const bool usePageDilation = _AgesVsmViewMarking.x > 0.0f;
        const float2 pageDilationOffset = _AgesVsmViewMarking.x * pageDilationDither;
        for (uint i = 0u; i < _AgesVsmViewLightCounts.x; ++i)
        {
            const AgesVsmHandle handle = AgesVsmMakeHandle(_AgesVsmDirectionalLightIds[i]);
            if (backfaceCull)
            {
                const AgesVsmProjection projection = AgesVsmGetProjection(handle);
                // At least about 5 degrees of slack for normal error.
                const float sinAlpha = max(abs(projection.lightSourceRadius), 0.1f);
                if (dot(worldNormal, projection.lightDirection) < -sinAlpha)
                    continue;
            }
            AgesVsmMarkPageDirectional(handle, translatedWorld, usePageDilation, pageDilationOffset);
        }
    }

    // Local lights
    {
        const bool usePageDilation = _AgesVsmViewMarking.y > 0.0f;
        const float2 pageDilationOffset = _AgesVsmViewMarking.y * pageDilationDither;
        for (uint i = 0u; i < _AgesVsmViewLightCounts.y; ++i)
        {
            AgesVsmMarkPageLocal(AgesVsmMakeHandle(_AgesVsmLocalLightIds[i]), translatedWorld, sceneDepth,
                                 worldNormal, backfaceCull, usePageDilation, pageDilationOffset);
        }
    }
}

[numthreads(AGES_VSM_DEFAULT_CS_GROUP_X, 1, 1)]
void AgesVsmMarkCoarsePages(uint dispatchThreadId : SV_DispatchThreadID)
{
    // Remap [0, number of maps) to the full and single-page id ranges.
    uint id = dispatchThreadId;
    if (id < AgesVsmNumFullShadowMaps())
    {
        id += uint(AGES_VSM_MAX_SINGLE_PAGE_MAPS);
    }
    else
    {
        id -= AgesVsmNumFullShadowMaps();
        if (id >= AgesVsmNumSinglePageShadowMaps())
            return;
    }
    const AgesVsmHandle handle = AgesVsmMakeHandle(id);
    const AgesVsmProjection projection = AgesVsmGetProjection(handle);

    // No detail flag: coarse pages are large and often invalidated.
    const uint flags = AGES_VSM_FLAG_ALLOCATED | AGES_VSM_FLAG_PRIMARY_REQUEST;

    if (projection.isUnreferenced)
        return;

    if (projection.lightType == AGES_VSM_LIGHT_TYPE_DIRECTIONAL)
    {
        // Coarser levels already cover supersets of finer ones, so the centre
        // page(s) of the coarse levels give low resolution data far out.
        if (projection.isCoarseClipLevel)
        {
            const float4 shadowUvz = mul(float4(projection.clipmapWorldOriginOffset, 1.0f), projection.translatedWorldToShadowUv);
            const float2 pageAddressFloat = shadowUvz.xy * float(AGES_VSM_LEVEL0_DIM_PAGES);
            // Addresses truncate, so take the surrounding four.
            const int4 lowHigh = clamp(int4(int2(floor(pageAddressFloat - 0.5f)), int2(ceil(pageAddressFloat - 0.5f))),
                                       0, AGES_VSM_LEVEL0_DIM_PAGES - 1);
            AgesVsmMarkCoarsePage(projection, AgesVsmCalcPageOffset(handle, 0u, uint2(lowHigh.xy)), flags);
            AgesVsmMarkCoarsePage(projection, AgesVsmCalcPageOffset(handle, 0u, uint2(lowHigh.xw)), flags);
            AgesVsmMarkCoarsePage(projection, AgesVsmCalcPageOffset(handle, 0u, uint2(lowHigh.zy)), flags);
            AgesVsmMarkCoarsePage(projection, AgesVsmCalcPageOffset(handle, 0u, uint2(lowHigh.zw)), flags);
        }
    }
    // Always mark the last mip of a distant light.
    else if (_AgesVsmViewMarking.w > 0.0f || handle.IsSinglePage())
    {
        AgesVsmMarkCoarsePage(projection, AgesVsmCalcPageOffset(handle, uint(AGES_VSM_MAX_MIP_LEVELS - 1), uint2(0u, 0u)), flags);
    }
}

#endif // AGES_VSM_PAGE_MARKING_HLSL
