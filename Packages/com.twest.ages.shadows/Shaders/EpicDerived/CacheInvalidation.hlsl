// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapCacheInvalidation.ush
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapCacheLoadBalancer.usf
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapPageOverlap.ush
// Original: Engine/Shaders/Private/Nanite/NaniteHZBCull.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Invalidation of cached pages under changed casters. Entry point:
// AgesVsmInvalidateInstancePages, one group per invalidation item (an item holds
// at most 64 instances, so the load balancer of the original is not needed).
// Runs against LAST frame's ids, projection records, page flags, allocated page
// rects and request flags; the bits it sets are read by the next
// AgesVsmUpdatePhysicalPageAddresses. Not ported: HZB occlusion of
// invalidations.
#ifndef AGES_VSM_CACHE_INVALIDATION_HLSL
#define AGES_VSM_CACHE_INVALIDATION_HLSL

#ifndef AGES_VSM_BIND_PROJECTION
#define AGES_VSM_BIND_PROJECTION
#endif

#include "Common/AgesVsmPageAccessCommon.hlsl"
#include "Common/AgesVsmProjectionStructs.hlsl"

// ---- screen rect and box culling --------------------------------------------
struct AgesVsmFrustumCull
{
    float3 rectMin;
    float3 rectMax;
    bool   isVisible;
};

// Rects are inclusive [min.xy, max.xy].
int AgesVsmMipLevelForRect(int4 rectPixels, int desiredFootprintPixels)
{
    const int maxPixelOffset = desiredFootprintPixels - 1;
    const int mipOffset = int(log2(float(desiredFootprintPixels))) - 1;
    // firstbithigh(0) is -1, so clamping at 0 also covers a one pixel rect.
    const int2 mipLevelXy = int2(firstbithigh(uint2(max(rectPixels.zw - rectPixels.xy, 0))));
    int mipLevel = max(max(mipLevelXy.x, mipLevelXy.y) - mipOffset, 0);
    // Alignment can cost a level: step up if the footprint still does not fit.
    mipLevel += any((rectPixels.zw >> mipLevel) - (rectPixels.xy >> mipLevel) > maxPixelOffset) ? 1 : 0;
    return mipLevel;
}

// Pixels whose centres the clip-space rect covers, inside a viewDim square.
int4 AgesVsmGetScreenRectPixels(int viewDim, AgesVsmFrustumCull cull)
{
    const float4 rectUv = saturate(float4(cull.rectMin.xy, cull.rectMax.xy) * float2(0.5f, -0.5f).xyxy + 0.5f).xwzy;
    int4 pixels = int4(rectUv * float(viewDim) + float4(0.5f, 0.5f, -0.5f, -0.5f));
    pixels.xy = max(pixels.xy, 0);
    pixels.zw = min(pixels.zw, viewDim - 1);
    return pixels;
}

AgesVsmFrustumCull AgesVsmBoxCullFrustumOrtho(float3 center, float3 extent, float4x4 localToWorld, float4x4 worldToClip, bool nearClip)
{
    AgesVsmFrustumCull cull;
    const float3 centerClip = mul(mul(float4(center, 1.0f), localToWorld), worldToClip).xyz;
    const float3 clipDelta = abs(extent.x * mul(localToWorld[0], worldToClip).xyz)
                           + abs(extent.y * mul(localToWorld[1], worldToClip).xyz)
                           + abs(extent.z * mul(localToWorld[2], worldToClip).xyz);
    cull.rectMin = centerClip - clipDelta;
    cull.rectMax = centerClip + clipDelta;
    cull.isVisible = cull.rectMax.z > 0.0f;     // far clip
    if (nearClip)
        cull.isVisible = cull.isVisible && cull.rectMin.z < 1.0f;
    cull.isVisible = cull.isVisible && !(any(cull.rectMax.xy < -1.0f) || any(cull.rectMin.xy > 1.0f));
    return cull;
}

AgesVsmFrustumCull AgesVsmBoxCullFrustumPerspective(float3 center, float3 extent, float4x4 localToWorld, float4x4 worldToClip, float4x4 viewToClip)
{
    AgesVsmFrustumCull cull;

    const float4 dx = (2.0f * extent.x) * mul(localToWorld[0], worldToClip);
    const float4 dy = (2.0f * extent.y) * mul(localToWorld[1], worldToClip);
    const float4 dz = (2.0f * extent.z) * mul(localToWorld[2], worldToClip);
    const float4 corner = mul(mul(float4(center - extent, 1.0f), localToWorld), worldToClip);

    float minW = 3.402823e+38f;
    float maxW = -3.402823e+38f;
    float4 planesMin = float4(1.0f, 1.0f, 1.0f, 1.0f);
    cull.rectMin = float3(1.0f, 1.0f, 1.0f);
    cull.rectMax = float3(-1.0f, -1.0f, -1.0f);

    [unroll]
    for (uint i = 0u; i < 8u; ++i)
    {
        const float4 p = corner
            + ((i & 1u) != 0u ? dx : float4(0.0f, 0.0f, 0.0f, 0.0f))
            + ((i & 2u) != 0u ? dy : float4(0.0f, 0.0f, 0.0f, 0.0f))
            + ((i & 4u) != 0u ? dz : float4(0.0f, 0.0f, 0.0f, 0.0f));
        minW = min(minW, p.w);
        maxW = max(maxW, p.w);
        planesMin = min(planesMin, float4(p.xy, -p.xy) - p.w);
        const float2 screen = p.xy / p.w;
        cull.rectMin.xy = min(cull.rectMin.xy, screen);
        cull.rectMax.xy = max(cull.rectMax.xy, screen);
    }

    const float minZ = maxW * viewToClip[2][2] + viewToClip[3][2];
    const float maxZ = minW * viewToClip[2][2] + viewToClip[3][2];

    // Near is z = 1, far is z = 0.
    cull.isVisible = maxW > minZ && 0.0f < maxZ;

    if (minW <= 0.0f && maxW > 0.0f)
    {
        cull.rectMin = float3(-1.0f, -1.0f, -1.0f);
        cull.rectMax = float3(1.0f, 1.0f, 1.0f);
    }
    else
    {
        cull.rectMin.z = minZ / maxW;
        cull.rectMax.z = maxZ / minW;
    }

    cull.isVisible = cull.isVisible && !any(planesMin > 0.0f);
    return cull;
}

// ---- page overlap -------------------------------------------------------------
AGES_VSM_BUFFER(uint4, _AgesVsmAllocatedPageRects);
AGES_VSM_TEXTURE2D_UINT(_AgesVsmPageFlags);     // with the hierarchy mips

bool AgesVsmTestPageFlagMask(uint pageFlags, uint pageFlagMask)
{
    if ((pageFlags & (pageFlagMask & AGES_VSM_FLAG_TEST_ANY_MASK)) == 0u)
        return false;
    const uint allMask = pageFlagMask & AGES_VSM_FLAG_TEST_ALL_MASK;
    return (pageFlags & allMask) == allMask;
}

// True if any page of the inclusive page rect carries the flags (hierarchical lookup).
bool AgesVsmOverlapsAnyValidPage(AgesVsmHandle handle, uint mipLevel, uint4 rectPages, uint flagMask, bool detailGeometry)
{
    if (any(rectPages.zw < rectPages.xy))
        return false;

    const uint mask = flagMask | (detailGeometry ? AGES_VSM_FLAG_DETAIL_GEOMETRY : 0u);
    const uint hMipLevel = uint(AgesVsmMipLevelForRect(int4(rectPages), 2));
    const AgesVsmPageOffset pageOffset = AgesVsmCalcPageOffset(handle, mipLevel, rectPages.xy);
    uint4 pageFlags = AgesVsmGatherPageTable(_AgesVsmPageFlags, pageOffset.texelAddress, hMipLevel);

    rectPages >>= hMipLevel;
    // Mask off the right texels for a one-wide footprint and the bottom ones for a one-tall one.
    pageFlags.yz = (rectPages.x == rectPages.z) ? uint2(0u, 0u) : pageFlags.yz;
    pageFlags.xy = (rectPages.y == rectPages.w) ? uint2(0u, 0u) : pageFlags.xy;

    return AgesVsmTestPageFlagMask(pageFlags.x | pageFlags.y | pageFlags.z | pageFlags.w, mask);
}

// Small casters only invalidate pages that were drawn with all geometry.
bool AgesVsmIsDetailGeometry(bool cacheAsStatic, bool isClustered, float instancePixelEstRadius)
{
    if (AgesVsmExcludeNonClusteredFromCoarsePages())
        return !isClustered;
    if (cacheAsStatic)
        return instancePixelEstRadius < AgesVsmCoarsePagePixelThresholdStatic();
    if (isClustered)
        return instancePixelEstRadius < AgesVsmCoarsePagePixelThresholdDynamicCluster();
    return instancePixelEstRadius < AgesVsmCoarsePagePixelThresholdDynamic();
}

// ---- invalidation ---------------------------------------------------------------
AGES_VSM_BUFFER(AgesVsmGpuInstance, _AgesVsmInstances);
AGES_VSM_BUFFER(AgesVsmInvalidationItem, _AgesVsmInvalidationItems);
AGES_VSM_BUFFER(uint, _AgesVsmDynamicPrimitives);      // one bit per primitive index
AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmPageRequestFlags);

uint _AgesVsmInvalidationItemOffset;
uint _AgesVsmDynamicPrimitiveWords;

bool AgesVsmShouldCacheAsStatic(uint primitiveIndex, bool uncachedView)
{
    if (uncachedView)
        return false;
    const uint word = primitiveIndex >> 5u;
    if (word >= _AgesVsmDynamicPrimitiveWords)
        return false;   // unknown: treat as dynamic
    return (_AgesVsmDynamicPrimitives[word] & (1u << (primitiveIndex & 31u))) == 0u;
}

void AgesVsmInvalidateInstance(AgesVsmProjection projection, AgesVsmGpuInstance instance, uint overrideFlags)
{
    const bool isClustered = (instance.flags & AGES_VSM_INSTANCE_CLUSTERED) != 0u;
    const bool directional = projection.lightType == AGES_VSM_LIGHT_TYPE_DIRECTIONAL;

    // Into the SHADOW MAP's translated world, as a row-vector matrix.
    const float3 translation =
        (float3(instance.localToWorld[0].w, instance.localToWorld[1].w, instance.localToWorld[2].w)
         + projection.preViewTranslationHigh) + projection.preViewTranslationLow;
    const float4x4 localToTranslatedWorld = float4x4(
        float4(instance.localToWorld[0].x, instance.localToWorld[1].x, instance.localToWorld[2].x, 0.0f),
        float4(instance.localToWorld[0].y, instance.localToWorld[1].y, instance.localToWorld[2].y, 0.0f),
        float4(instance.localToWorld[0].z, instance.localToWorld[1].z, instance.localToWorld[2].z, 0.0f),
        float4(translation, 1.0f));

    const float3 scale = float3(length(localToTranslatedWorld[0].xyz), length(localToTranslatedWorld[1].xyz),
                                length(localToTranslatedWorld[2].xyz));
    const float worldRadius = length(instance.localBoundsExtent * scale);
    const float3 translatedCenter = mul(float4(instance.localBoundsCenter, 1.0f), localToTranslatedWorld).xyz;

    // Local lights cull by distance first.
    if (!directional)
    {
        const float reach = projection.lightRadius + worldRadius;
        if (dot(translatedCenter, translatedCenter) > reach * reach)
            return;
    }

    const float4x4 uvToClip = float4x4(
        float4(2.0f, 0.0f, 0.0f, 0.0f),
        float4(0.0f, -2.0f, 0.0f, 0.0f),
        float4(0.0f, 0.0f, 1.0f, 0.0f),
        float4(-1.0f, 1.0f, 0.0f, 1.0f));
    const float4x4 translatedWorldToClip = mul(projection.translatedWorldToShadowUv, uvToClip);

    AgesVsmFrustumCull cull;
    float pixelEstRadius;
    if (directional)
    {
        cull = AgesVsmBoxCullFrustumOrtho(instance.localBoundsCenter, instance.localBoundsExtent,
                                          localToTranslatedWorld, translatedWorldToClip, false);
        pixelEstRadius = worldRadius * projection.shadowViewToClip[0][0];
    }
    else
    {
        cull = AgesVsmBoxCullFrustumPerspective(instance.localBoundsCenter, instance.localBoundsExtent,
                                                localToTranslatedWorld, translatedWorldToClip, projection.shadowViewToClip);
        const float4 radiusClipH = mul(float4(worldRadius, 0.0f, length(translatedCenter), 1.0f), projection.shadowViewToClip);
        pixelEstRadius = abs(radiusClipH.x / radiusClipH.w);
    }
    pixelEstRadius *= float(AGES_VSM_VIRTUAL_RESOLUTION);

    if (!cull.isVisible)
        return;

    const bool cacheAsStatic = AgesVsmShouldCacheAsStatic(instance.primitiveIndex, projection.isUncached);
    uint invalidationFlags = cacheAsStatic ? AGES_VSM_EXTENDED_FLAG_INVALIDATE_STATIC : AGES_VSM_EXTENDED_FLAG_INVALIDATE_DYNAMIC;
    if (overrideFlags != 0u)
        invalidationFlags = overrideFlags;
    const bool invalidateStaticPage = (invalidationFlags & AGES_VSM_EXTENDED_FLAG_INVALIDATE_STATIC) != 0u;

    if (projection.handle.IsSinglePage())
    {
        const AgesVsmPageOffset pageOffset = AgesVsmCalcPageOffset(projection.handle, uint(AGES_VSM_MAX_MIP_LEVELS - 1), uint2(0u, 0u));
        InterlockedOr(_AgesVsmPageRequestFlags[pageOffset.texelAddress], AGES_VSM_EXTENDED_FLAG_INVALIDATE_STATIC);
        return;
    }

    // A local map loops over its mips; a clipmap level has only one.
    const uint numMipLevels = projection.clipmapLevelCountRemaining <= 0 ? uint(AGES_VSM_MAX_MIP_LEVELS) : 1u;
    for (uint mipLevel = projection.minMipLevel; mipLevel < numMipLevels; ++mipLevel)
    {
        const int viewDim = int(uint(AGES_VSM_VIRTUAL_RESOLUTION) >> mipLevel);
        const int4 pixels = AgesVsmGetScreenRectPixels(viewDim, cull);

        // All allocated pages, including ones not referenced this frame.
        uint4 rectPages = uint4(max(pixels, 0)) >> AGES_VSM_LOG2_PAGE_SIZE;
        const uint4 bounds = _AgesVsmAllocatedPageRects[projection.handle.GetDataIndex() * uint(AGES_VSM_MAX_MIP_LEVELS) + mipLevel];
        rectPages = uint4(max(rectPages.xy, bounds.xy), min(rectPages.zw, bounds.zw));
        if (any(pixels.zw < pixels.xy))
            rectPages = uint4(1u, 1u, 0u, 0u);      // covers no pixel centre

        const bool detailGeometry = AgesVsmIsDetailGeometry(invalidateStaticPage, isClustered, pixelEstRadius);
        pixelEstRadius *= 0.5f;

        if (!AgesVsmOverlapsAnyValidPage(projection.handle, mipLevel, rectPages, AGES_VSM_FLAG_ALLOCATED, detailGeometry))
            continue;

        const AgesVsmLevelOffset levelOffset = AgesVsmCalcPageTableLevelOffset(projection.handle, mipLevel);
        // With dynamic coarse pages force-cached, dynamic changes only touch detail pages.
        const uint testFlags = AGES_VSM_FLAG_ALLOCATED
            | ((projection.forceCacheDynamicCoarse && !invalidateStaticPage) ? AGES_VSM_FLAG_DETAIL_GEOMETRY : 0u);
        for (uint y = rectPages.y; y <= rectPages.w; ++y)
        {
            for (uint x = rectPages.x; x <= rectPages.z; ++x)
            {
                const uint2 entry = AgesVsmCalcPageOffset(levelOffset, mipLevel, uint2(x, y)).texelAddress;
                if ((_AgesVsmPageFlags[entry] & testFlags) == testFlags)
                {
                    // Not through the page table: pages not requested this frame are not in it.
                    // The next physical page update reads this bit.
                    InterlockedOr(_AgesVsmPageRequestFlags[entry], invalidationFlags);
                }
            }
        }
    }
}

[numthreads(AGES_VSM_INVALIDATION_BATCH, 1, 1)]
void AgesVsmInvalidateInstancePages(uint3 groupId : SV_GroupID, uint groupThreadIndex : SV_GroupIndex)
{
    const AgesVsmInvalidationItem item = _AgesVsmInvalidationItems[_AgesVsmInvalidationItemOffset + groupId.x];
    if (groupThreadIndex >= item.instanceCount)
        return;

    const AgesVsmGpuInstance instance = _AgesVsmInstances[item.firstInstance + groupThreadIndex];
    const uint required = AGES_VSM_INSTANCE_VALID | AGES_VSM_INSTANCE_CAST_SHADOW;
    if ((instance.flags & required) != required || (instance.flags & AGES_VSM_INSTANCE_HIDDEN) != 0u)
        return;

    const uint vsmId = item.payload >> AGES_VSM_INVALIDATION_PAYLOAD_FLAG_BITS;
    const bool forceStatic = (item.payload & AGES_VSM_INVALIDATION_FORCE_STATIC) != 0u;

    AgesVsmInvalidateInstance(AgesVsmGetProjection(vsmId), instance,
                              forceStatic ? AGES_VSM_EXTENDED_FLAG_INVALIDATE_STATIC : 0u);
}

#endif // AGES_VSM_CACHE_INVALIDATION_HLSL
