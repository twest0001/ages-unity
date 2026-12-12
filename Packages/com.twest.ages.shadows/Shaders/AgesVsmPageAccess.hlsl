// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code: the page-access API promised in Contract/AgesVsmGpu.hlsl, over
// the page-table kernels in EpicDerived/. This is the only file a caster
// rasteriser needs (include it after, or instead of, the contract header).
//
// It declares these resources; do not declare them again (bind them with
// AgesVsmFrameContext.BindForRaster):
//   cbuffer _AgesVsmConstants
//   Texture2D<uint>            _AgesVsmPageTable
//   Texture2D<uint>            _AgesVsmPageFlags
//   RWTexture2DArray<uint>     _AgesVsmPhysicalPool
//   StructuredBuffer<uint4>    _AgesVsmUncachedPageRects
//
// Tests that run without the page pipeline include
// Tests/AgesVsmPageAccessStub.hlsl instead of this file.
#ifndef AGES_VSM_PAGE_ACCESS_HLSL
#define AGES_VSM_PAGE_ACCESS_HLSL

#include "Contract/AgesVsmGpu.hlsl"
#include "AgesVsmBindings.hlsl"

#ifndef AGES_VSM_BIND_PAGE_TABLE
#define AGES_VSM_BIND_PAGE_TABLE
#endif
#ifndef AGES_VSM_BIND_PAGE_FLAGS
#define AGES_VSM_BIND_PAGE_FLAGS
#endif
#include "EpicDerived/Common/AgesVsmPageAccessCommon.hlsl"

AGES_VSM_RWTEXTURE2DARRAY_UINT(_AgesVsmPhysicalPool);
AGES_VSM_BUFFER(uint4, _AgesVsmUncachedPageRects);

// True if the texel of map `vsmId` at `mip` must be rasterised this frame:
// allocated, valid for rendering, and uncached for the chosen slice.
// physicalTexel.z is the pool slice. Pass isStaticCaster = false for raster views
// flagged AGES_VSM_VIEW_FLAG_UNCACHED (an uncached map has dynamic pages only).
// Single-page maps use mip 7 and page 0.
bool AgesVsmVirtualToPhysicalForRaster(int vsmId, uint mip, uint2 virtualTexel, bool isStaticCaster,
                                       out uint3 physicalTexel)
{
    physicalTexel = uint3(0u, 0u, 0u);
    if (vsmId < 0 || mip >= uint(AGES_VSM_MAX_MIP_LEVELS))
        return false;

    const uint2 virtualPage = virtualTexel >> AGES_VSM_LOG2_PAGE_SIZE;
    if (any(virtualPage >= AgesVsmCalcLevelDimsPages(mip)))
        return false;

    const AgesVsmPageOffset pageOffset = AgesVsmCalcPageOffset(vsmId, mip, virtualPage);
    const AgesVsmPhysicalPage entry = AgesVsmGetPhysicalPage(pageOffset);
    if (!entry.isThisLodValidForRendering)
        return false;

    const bool separateStatic = AgesVsmStaticCachedArrayIndex() != 0u;
    const uint wantedFlag = separateStatic
        ? (isStaticCaster ? AGES_VSM_FLAG_STATIC_UNCACHED : AGES_VSM_FLAG_DYNAMIC_UNCACHED)
        : AGES_VSM_FLAG_ANY_UNCACHED;
    if ((AgesVsmGetPageFlag(pageOffset) & wantedFlag) == 0u)
        return false;

    physicalTexel.xy = entry.physicalAddress * uint(AGES_VSM_PAGE_SIZE) + (virtualTexel & AGES_VSM_PAGE_SIZE_MASK);
    physicalTexel.z = (separateStatic && isStaticCaster) ? AgesVsmStaticCachedArrayIndex() : 0u;
    return true;
}

// Rect of pages needing raster: (min.x, min.y, max.x, max.y), inclusive, in
// pages of that mip; empty when min > max. It covers both slices (a superset for
// either one). Single-page maps are recorded at mip 7.
uint4 AgesVsmUncachedPageRect(int vsmId, uint mip, bool isStaticCaster)
{
    const uint4 emptyRect = uint4(AGES_VSM_LEVEL0_DIM_PAGES, AGES_VSM_LEVEL0_DIM_PAGES, 0u, 0u);
    if (vsmId < 0 || mip >= uint(AGES_VSM_MAX_MIP_LEVELS))
        return emptyRect;

    const uint rectMip = vsmId < AGES_VSM_MAX_SINGLE_PAGE_MAPS ? uint(AGES_VSM_MAX_MIP_LEVELS - 1) : mip;
    return _AgesVsmUncachedPageRects[uint(vsmId) * uint(AGES_VSM_MAX_MIP_LEVELS) + rectMip];
}

// Reversed-Z depth, nearest wins. Depths at or below the far plane write nothing.
void AgesVsmWriteDepth(uint3 physicalTexel, float deviceZ)
{
    if (deviceZ > 0.0f)
        InterlockedMax(_AgesVsmPhysicalPool[physicalTexel], asuint(deviceZ));
}

#endif // AGES_VSM_PAGE_ACCESS_HLSL
