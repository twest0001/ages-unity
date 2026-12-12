// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapPageOverlap.ush
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapPageCacheCommon.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Which pages a caster must be drawn into. Includer: AgesVsmPageAccess.hlsl and
// the caster math (AgesVsmCasterRectMip) first. The receiver mask test is built
// with AGES_VSM_RECEIVER_MASK; the HZB test is in AgesVsmHzbTest.hlsl.
#ifndef AGES_VSM_PAGE_OVERLAP_HLSL
#define AGES_VSM_PAGE_OVERLAP_HLSL

bool AgesVsmTestPageFlagMask(uint pageFlags, uint pageFlagMask)
{
    // Flags tested for "any set".
    const uint anyMask = pageFlagMask & AGES_VSM_FLAG_TEST_ANY_MASK;
    if ((pageFlags & anyMask) == 0u)
        return false;
    // Flags that must all be set.
    const uint allMask = pageFlagMask & AGES_VSM_FLAG_TEST_ALL_MASK;
    return (pageFlags & allMask) == allMask;
}

// True if any flag of the mask is set on at least one page of the inclusive
// rect (a hierarchical lookup, so only AGES_VSM_FLAG_* bits). With
// detailGeometry, a page must also be marked for detail geometry.
bool AgesVsmOverlapsAnyValidPage(int vsmId, uint mipLevel, uint4 rectPages, uint inFlagMask, bool detailGeometry)
{
    if (any(rectPages.zw < rectPages.xy))
        return false;

    const uint flagMask = inFlagMask | (detailGeometry ? AGES_VSM_FLAG_DETAIL_GEOMETRY : 0u);
    const uint hMipLevel = AgesVsmCasterRectMip(rectPages);
    const AgesVsmPageOffset pageOffset = AgesVsmCalcPageOffset(vsmId, mipLevel, rectPages.xy);
    uint4 flags2x2 = AgesVsmGatherPageTable(_AgesVsmPageFlags, pageOffset.texelAddress, hMipLevel);

    const uint4 unit = rectPages >> hMipLevel;
    flags2x2.yz = (unit.x == unit.z) ? uint2(0u, 0u) : flags2x2.yz;   // one entry wide
    flags2x2.xy = (unit.y == unit.w) ? uint2(0u, 0u) : flags2x2.xy;   // one entry tall

    return AgesVsmTestPageFlagMask(flags2x2.x | flags2x2.y | flags2x2.z | flags2x2.w, flagMask);
}

#if AGES_VSM_RECEIVER_MASK
#include "../Common/AgesVsmReceiverMask.hlsl"

AGES_VSM_TEXTURE2D_UINT(_AgesVsmReceiverMask);      // with its hierarchy mips

// True if a receiver of this frame is in the inclusive texel rect.
bool AgesVsmOverlapsReceiverMask(int vsmId, uint mipLevel, uint4 rectTexels)
{
    // In half pages, one mask word each.
    const uint4 rectWords = rectTexels >> (AGES_VSM_LOG2_PAGE_SIZE - 1u);
    const uint hMipLevel = AgesVsmCasterRectMip(rectWords);
    const AgesVsmPageOffset pageOffset =
        AgesVsmCalcPageOffset(vsmId, mipLevel, rectTexels.xy >> AGES_VSM_LOG2_PAGE_SIZE);
    const uint2 address = pageOffset.texelAddress * 2u + (rectWords.xy & 1u);

    // The rect in the bits of the 2 x 2 words gathered at that mip.
    const uint2 origin = (rectWords.xy >> hMipLevel) << (2u + hMipLevel);
    const uint4 bits = ((rectTexels >> (AGES_VSM_LOG2_PAGE_SIZE - AGES_VSM_LOG2_RECEIVER_MASK_SIZE))
        - origin.xyxy) >> hMipLevel;
    return AgesVsmIntersectMask8x8(AgesVsmGatherPageTable(_AgesVsmReceiverMask, address, hMipLevel), bits.xy, bits.zw);
}
#endif

// Casters that stay still are cached in the static slice. Without static
// separation there is one slice and any uncached page is drawn.
uint AgesVsmGetPageFlagMaskForRendering(bool cacheAsStatic, bool separateStatic)
{
    if (!separateStatic)
        return AGES_VSM_FLAG_ANY_UNCACHED;
    return cacheAsStatic ? AGES_VSM_FLAG_STATIC_UNCACHED : AGES_VSM_FLAG_DYNAMIC_UNCACHED;
}

// A footprint small enough that the instance is skipped on coarse pages (those
// not marked for detail geometry). `radiusTexels` is the bounds radius in the
// view's virtual texels.
bool AgesVsmIsDetailGeometry(bool cacheAsStatic, bool isClustered, float radiusTexels)
{
    if (AgesVsmExcludeNonClusteredFromCoarsePages() != 0u)
        return !isClustered;
    if (cacheAsStatic)
        return radiusTexels < AgesVsmCoarsePagePixelThresholdStatic();
    if (isClustered)
        return radiusTexels < AgesVsmCoarsePagePixelThresholdDynamicCluster();
    return radiusTexels < AgesVsmCoarsePagePixelThresholdDynamic();
}

#endif // AGES_VSM_PAGE_OVERLAP_HLSL
