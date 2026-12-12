// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. Stand-in for ../AgesVsmPageAccess.hlsl for caster-raster tests:
// the same three functions with an identity page mapping (virtual texel =
// physical texel) for any map id. No page table, flags or constants needed.
//
// Declares RWTexture2DArray<uint> _AgesVsmPhysicalPool (slice 0 dynamic,
// slice 1 static if present). Texels outside the bound texture are rejected, so
// a test pool only needs to be as large as the area it draws.
//
// Optional macros, defined before the include:
//   AGES_VSM_STUB_RECT_PAGES   uint4 returned as the uncached page rect
#ifndef AGES_VSM_PAGE_ACCESS_HLSL
#define AGES_VSM_PAGE_ACCESS_HLSL

#include "../Contract/AgesVsmGpu.hlsl"
#include "../AgesVsmBindings.hlsl"

AGES_VSM_RWTEXTURE2DARRAY_UINT(_AgesVsmPhysicalPool);

bool AgesVsmVirtualToPhysicalForRaster(int vsmId, uint mip, uint2 virtualTexel, bool isStaticCaster,
                                       out uint3 physicalTexel)
{
    physicalTexel = uint3(0u, 0u, 0u);
    if (vsmId < 0 || mip >= uint(AGES_VSM_MAX_MIP_LEVELS))
        return false;
    if (any(virtualTexel >= (uint(AGES_VSM_VIRTUAL_RESOLUTION) >> mip)))
        return false;

    uint width, height, slices;
    _AgesVsmPhysicalPool.GetDimensions(width, height, slices);
    const uint slice = (isStaticCaster && slices > 1u) ? 1u : 0u;
    if (virtualTexel.x >= width || virtualTexel.y >= height)
        return false;

    physicalTexel = uint3(virtualTexel, slice);
    return true;
}

uint4 AgesVsmUncachedPageRect(int vsmId, uint mip, bool isStaticCaster)
{
#ifdef AGES_VSM_STUB_RECT_PAGES
    return AGES_VSM_STUB_RECT_PAGES;
#else
    const uint last = ((uint(AGES_VSM_VIRTUAL_RESOLUTION) >> mip) / uint(AGES_VSM_PAGE_SIZE)) - 1u;
    return uint4(0u, 0u, last, last);
#endif
}

void AgesVsmWriteDepth(uint3 physicalTexel, float deviceZ)
{
    if (deviceZ > 0.0f)
        InterlockedMax(_AgesVsmPhysicalPool[physicalTexel], asuint(deviceZ));
}

#endif // AGES_VSM_PAGE_ACCESS_HLSL
