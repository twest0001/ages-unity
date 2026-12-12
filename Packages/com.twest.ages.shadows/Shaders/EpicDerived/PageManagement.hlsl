// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapPageManagement.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Page table bookkeeping after allocation. Entry points: AgesVsmGenerateHierarchicalPageFlags,
// AgesVsmGeneratePageRectBounds, AgesVsmPropagateMappedMips.
// The original builds the rect bounds in the same kernel as the flag hierarchy;
// they are separate here, and so is the receiver mask hierarchy
// (AgesVsmGenerateHierarchicalReceiverMasks, with AGES_VSM_RECEIVER_MASK).
#ifndef AGES_VSM_PAGE_MANAGEMENT_HLSL
#define AGES_VSM_PAGE_MANAGEMENT_HLSL

#ifndef AGES_VSM_BIND_PROJECTION
#define AGES_VSM_BIND_PROJECTION
#endif

#include "Common/AgesVsmPageAccessCommon.hlsl"
#include "Common/AgesVsmProjectionStructs.hlsl"
#include "Common/AgesVsmPerPageDispatch.hlsl"

#define AGES_VSM_DEFAULT_CS_GROUP_X 256

AGES_VSM_BUFFER(AgesVsmPageMetadata, _AgesVsmPageMetadataIn);
// Mip 0 of the page flags, then the six hierarchy mips.
AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmPageFlagsOut);
AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmPageFlagsMip1);
AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmPageFlagsMip2);
AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmPageFlagsMip3);
AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmPageFlagsMip4);
AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmPageFlagsMip5);
AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmPageFlagsMip6);

// ORs the flag into one hierarchy mip; true when whoever set it already continues upwards.
#define AGES_VSM_PROCESS_LEVEL(slot, mipTexture)                                          \
    if ((slot) < maxHLevel && !done)                                                      \
    {                                                                                     \
        uint previous = 0u;                                                               \
        InterlockedOr(mipTexture[entry >> ((slot) + 1u)], flag, previous);                \
        done = previous == flag;                                                          \
    }

[numthreads(AGES_VSM_DEFAULT_CS_GROUP_X, 1, 1)]
void AgesVsmGenerateHierarchicalPageFlags(uint threadId : SV_DispatchThreadID)
{
    if (threadId >= AgesVsmMaxPhysicalPages())
        return;

    const AgesVsmPageMetadata metadata = _AgesVsmPageMetadataIn[threadId];
    if (metadata.flags == 0u)
        return;

    const AgesVsmHandle handle = AgesVsmMakeHandle(metadata.vsmId);
    // No hierarchy for single-page maps.
    if (handle.IsSinglePage())
        return;

    const uint2 entry = AgesVsmCalcPageOffset(handle, metadata.mipLevel, metadata.pageAddress).GetResourceAddress();
    const uint flag = _AgesVsmPageFlagsOut[entry] & AGES_VSM_PAGE_FLAGS_BITS_MASK;
    if (flag == 0u)
        return;

    // A mip pyramid over each mip level of the page table.
    const uint maxHLevel = uint(AGES_VSM_MAX_MIP_LEVELS) - metadata.mipLevel;
    bool done = false;
    AGES_VSM_PROCESS_LEVEL(0u, _AgesVsmPageFlagsMip1);
    AGES_VSM_PROCESS_LEVEL(1u, _AgesVsmPageFlagsMip2);
    AGES_VSM_PROCESS_LEVEL(2u, _AgesVsmPageFlagsMip3);
    AGES_VSM_PROCESS_LEVEL(3u, _AgesVsmPageFlagsMip4);
    AGES_VSM_PROCESS_LEVEL(4u, _AgesVsmPageFlagsMip5);
    AGES_VSM_PROCESS_LEVEL(5u, _AgesVsmPageFlagsMip6);
}

#undef AGES_VSM_PROCESS_LEVEL

#if AGES_VSM_RECEIVER_MASK
#include "Common/AgesVsmReceiverMask.hlsl"

AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmReceiverMaskMip0);
AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmReceiverMaskMip1);
AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmReceiverMaskMip2);
AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmReceiverMaskMip3);
AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmReceiverMaskMip4);
AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmReceiverMaskMip5);
AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmReceiverMaskMip6);
AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmReceiverMaskMip7);
// Read only here: the eight mask mips use up Unity's limit of writable resources.
AGES_VSM_TEXTURE2D_UINT(_AgesVsmPageFlags);

// Shrinks the word into its quarter of the parent word and ORs it in.
#define AGES_VSM_PROCESS_MASK_LEVEL(slot, mipTexture)                                     \
    if ((slot) < maxHLevel)                                                               \
    {                                                                                     \
        mask = AgesVsmMipMask4x4(mask, address & 1u);                                     \
        address >>= 1u;                                                                   \
        InterlockedOr(mipTexture[address], mask);                                         \
    }

[numthreads(AGES_VSM_DEFAULT_CS_GROUP_X, 1, 1)]
void AgesVsmGenerateHierarchicalReceiverMasks(uint threadId : SV_DispatchThreadID)
{
    if (threadId >= AgesVsmMaxPhysicalPages())
        return;

    const AgesVsmPageMetadata metadata = _AgesVsmPageMetadataIn[threadId];
    if (metadata.flags == 0u)
        return;

    const AgesVsmHandle handle = AgesVsmMakeHandle(metadata.vsmId);
    if (handle.IsSinglePage() || !AgesVsmGetProjection(handle).useReceiverMask)
        return;

    const uint2 entry = AgesVsmCalcPageOffset(handle, metadata.mipLevel, metadata.pageAddress).GetResourceAddress();
    if ((_AgesVsmPageFlags[entry] & AGES_VSM_PAGE_FLAGS_BITS_MASK) == 0u)
        return;

    const uint maxHLevel = uint(AGES_VSM_MAX_MIP_LEVELS) - metadata.mipLevel;
    uint mask = AgesVsmMipMask8x8(AgesVsmGatherPageTableRw(_AgesVsmReceiverMaskMip0, entry * 2u));
    uint2 address = entry;
    InterlockedOr(_AgesVsmReceiverMaskMip1[address], mask);
    AGES_VSM_PROCESS_MASK_LEVEL(0u, _AgesVsmReceiverMaskMip2);
    AGES_VSM_PROCESS_MASK_LEVEL(1u, _AgesVsmReceiverMaskMip3);
    AGES_VSM_PROCESS_MASK_LEVEL(2u, _AgesVsmReceiverMaskMip4);
    AGES_VSM_PROCESS_MASK_LEVEL(3u, _AgesVsmReceiverMaskMip5);
    AGES_VSM_PROCESS_MASK_LEVEL(4u, _AgesVsmReceiverMaskMip6);
    AGES_VSM_PROCESS_MASK_LEVEL(5u, _AgesVsmReceiverMaskMip7);
}

#undef AGES_VSM_PROCESS_MASK_LEVEL
#endif

// uint4 (min.xy, max.xy inclusive) per map and mip; initialised empty by AgesVsmInitPageRectBounds.
AGES_VSM_RWBUFFER(uint4, _AgesVsmUncachedPageRectsOut);
AGES_VSM_RWBUFFER(uint4, _AgesVsmAllocatedPageRectsOut);

[numthreads(AGES_VSM_DEFAULT_CS_GROUP_X, 1, 1)]
void AgesVsmGeneratePageRectBounds(uint threadId : SV_DispatchThreadID)
{
    if (threadId >= AgesVsmMaxPhysicalPages())
        return;

    const AgesVsmPageMetadata metadata = _AgesVsmPageMetadataIn[threadId];
    if (metadata.flags == 0u)
        return;

    const AgesVsmHandle handle = AgesVsmMakeHandle(metadata.vsmId);
    const uint2 entry = AgesVsmCalcPageOffset(handle, metadata.mipLevel, metadata.pageAddress).GetResourceAddress();
    const uint flag = _AgesVsmPageFlagsOut[entry] & AGES_VSM_PAGE_FLAGS_BITS_MASK;
    if (flag == 0u)
        return;

    // A single-page map is only valid at the last level; that rect filters the other levels out.
    const uint mipLevel = handle.IsSinglePage() ? uint(AGES_VSM_MAX_MIP_LEVELS - 1) : metadata.mipLevel;
    const uint2 pageAddress = metadata.pageAddress;
    const uint index = handle.GetDataIndex() * uint(AGES_VSM_MAX_MIP_LEVELS) + mipLevel;

    InterlockedMin(_AgesVsmAllocatedPageRectsOut[index].x, pageAddress.x);
    InterlockedMin(_AgesVsmAllocatedPageRectsOut[index].y, pageAddress.y);
    InterlockedMax(_AgesVsmAllocatedPageRectsOut[index].z, pageAddress.x);
    InterlockedMax(_AgesVsmAllocatedPageRectsOut[index].w, pageAddress.y);

    // The rendering rect only covers pages with something uncached.
    if ((flag & AGES_VSM_FLAG_ANY_UNCACHED) != 0u)
    {
        InterlockedMin(_AgesVsmUncachedPageRectsOut[index].x, pageAddress.x);
        InterlockedMin(_AgesVsmUncachedPageRectsOut[index].y, pageAddress.y);
        InterlockedMax(_AgesVsmUncachedPageRectsOut[index].z, pageAddress.x);
        InterlockedMax(_AgesVsmUncachedPageRectsOut[index].w, pageAddress.y);
    }
}

AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmPageTableOut);

// Clipmaps: each level is its own map using mip 0, so holes take pages from
// coarser levels. Local lights: holes take pages from their coarser mips.
// Only entries valid at their own level are ever used as a source, which keeps
// the result deterministic although the table is read while others write it.
[numthreads(AGES_VSM_PER_PAGE_THREAD_GROUP_SIZE_XY, AGES_VSM_PER_PAGE_THREAD_GROUP_SIZE_XY, 1)]
void AgesVsmPropagateMappedMips(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const AgesVsmPerPageSetup setup = AgesVsmSetupPerPage(dispatchThreadId);
    if (!setup.valid || setup.handle.IsSinglePage())
        return;

    const AgesVsmProjection projection = AgesVsmGetProjection(setup.handle);

    if (projection.lightType == AGES_VSM_LIGHT_TYPE_DIRECTIONAL)
    {
        const uint loopEndXY = uint(AGES_VSM_LEVEL0_DIM_PAGES);
        // Each thread resolves 2x2 quads of pages with one shared coarser-page search.
        const uint loopStrideQuad = setup.loopStride * 2u;
        for (uint pageY = setup.loopStart.y << 1u; pageY < loopEndXY; pageY += loopStrideQuad)
        {
            for (uint pageX = setup.loopStart.x << 1u; pageX < loopEndXY; pageX += loopStrideQuad)
            {
                const uint2 level0Page = uint2(pageX, pageY);   // top-left of the quad

                uint2 quadEntry[4];
                bool notMapped[4];
                bool anyNotMapped = false;
                [unroll]
                for (uint q = 0u; q < 4u; ++q)
                {
                    const uint2 quadPage = level0Page + uint2(q & 1u, q >> 1u);
                    quadEntry[q] = AgesVsmCalcPageOffset(setup.handle, 0u, quadPage).GetResourceAddress();
                    notMapped[q] = !AgesVsmDecodePageTable(_AgesVsmPageTableOut[quadEntry[q]]).isThisLodValid;
                    anyNotMapped = anyNotMapped || notMapped[q];
                }

                [branch]
                if (anyNotMapped)
                {
                    const int offsetScale = AGES_VSM_LEVEL0_DIM_PAGES >> 2;
                    const int2 basePage = int2(level0Page) - offsetScale * projection.clipmapCornerRelativeOffset;

                    // First mapped page of a coarser level.
                    const uint remainingLevels = uint(max(projection.clipmapLevelCountRemaining, 0));
                    for (uint clipmapOffset = 1u; clipmapOffset < remainingLevels; ++clipmapOffset)
                    {
                        const AgesVsmHandle levelHandle = setup.handle.MakeOffset(int(clipmapOffset));
                        const AgesVsmProjection levelProjection = AgesVsmGetProjection(levelHandle);
                        const int2 levelOffset = offsetScale * levelProjection.clipmapCornerRelativeOffset;

                        const int2 levelPage = (basePage + (levelOffset << clipmapOffset)) >> clipmapOffset;
                        if (!AgesVsmIsPageAddressValid(levelPage, 0u))
                            continue;

                        const AgesVsmPageOffset levelEntry = AgesVsmCalcPageOffset(levelHandle, 0u, uint2(levelPage));
                        const AgesVsmPhysicalPage page = AgesVsmDecodePageTable(
                            _AgesVsmPageTableOut[levelEntry.texelAddress]);
                        if (page.isThisLodValid)
                        {
                            // The whole quad falls in this coarser page; fill every hole.
                            const uint encoded = AgesVsmEncodePageTable(page.physicalAddress, clipmapOffset);
                            [unroll]
                            for (uint q = 0u; q < 4u; ++q)
                            {
                                if (notMapped[q])
                                    _AgesVsmPageTableOut[quadEntry[q]] = encoded;
                            }
                            break;
                        }
                    }
                }
            }
        }
    }
    else
    {
        const int minLevel = int(setup.mipLevelStart);
        const uint loopEndXY = uint(AGES_VSM_LEVEL0_DIM_PAGES) >> setup.mipLevelStart;
        for (uint pageY = setup.loopStart.y; pageY < loopEndXY; pageY += setup.loopStride)
        {
            for (uint pageX = setup.loopStart.x; pageX < loopEndXY; pageX += setup.loopStride)
            {
                const uint2 minLevelPage = uint2(pageX, pageY);

                int mappedPageLevel = -1;
                uint2 mappedPhysicalAddress = uint2(0u, 0u);

                for (int level = AGES_VSM_MAX_MIP_LEVELS - 1; level >= minLevel; --level)
                {
                    const uint levelDelta = uint(level - minLevel);
                    const uint2 vPage = minLevelPage >> levelDelta;
                    const uint2 entry = AgesVsmCalcPageOffset(setup.handle, uint(level), vPage).GetResourceAddress();
                    const AgesVsmPhysicalPage page = AgesVsmDecodePageTable(_AgesVsmPageTableOut[entry]);

                    [branch]
                    if (page.isThisLodValid)
                    {
                        // Mapped: leave it and propagate it downwards.
                        mappedPageLevel = level;
                        mappedPhysicalAddress = page.physicalAddress;
                    }
                    else if (mappedPageLevel >= 0 && all((vPage << levelDelta) == minLevelPage))
                    {
                        // One thread writes each entry; all threads read it. Readers ignore
                        // these entries as their own-level bit stays clear.
                        _AgesVsmPageTableOut[entry] = AgesVsmEncodePageTable(mappedPhysicalAddress, uint(mappedPageLevel - level));
                    }
                }
            }
        }
    }
}

#endif // AGES_VSM_PAGE_MANAGEMENT_HLSL
