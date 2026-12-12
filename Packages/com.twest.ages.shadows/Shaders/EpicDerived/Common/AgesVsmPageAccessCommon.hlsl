// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapPageAccessCommon.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Page table encoding and virtual-to-physical translation.
// Includer: define the resource binding macros first. Define
// AGES_VSM_BIND_PAGE_TABLE and/or AGES_VSM_BIND_PAGE_FLAGS to declare
// _AgesVsmPageTable / _AgesVsmPageFlags and the lookups that read them.
#ifndef AGES_VSM_PAGE_ACCESS_COMMON_HLSL
#define AGES_VSM_PAGE_ACCESS_COMMON_HLSL

#include "AgesVsmHandle.hlsl"
#include "../AgesVsmUniforms.hlsl"

// NOTE: These page flags are combined hierarchically using bitwise *OR*, so plan/negate them appropriately.
// Marks pages that are allocated.
#define AGES_VSM_FLAG_ALLOCATED              (1u << 0)
// Marks pages whose dynamic pages are uncached.
#define AGES_VSM_FLAG_DYNAMIC_UNCACHED       (1u << 1)
// Marks pages whose static pages are uncached.
#define AGES_VSM_FLAG_STATIC_UNCACHED        (1u << 2)
// Marks pages that are not coarse: they include all geometry ("detail geometry" may skip coarse pages).
#define AGES_VSM_FLAG_DETAIL_GEOMETRY        (1u << 3)
// Page requested by primary visibility (pixels / froxels).
#define AGES_VSM_FLAG_PRIMARY_REQUEST        (1u << 4)
// Page requested by secondary visibility (prefiltered distant fallback).
#define AGES_VSM_FLAG_SECONDARY_REQUEST      (1u << 5)

// If the total bit count changes, check it does not overflow the page flags for all hierarchical mips.
#define AGES_VSM_PAGE_FLAGS_BITS_PER_HMIP    6u
#define AGES_VSM_PAGE_FLAGS_BITS_MASK        ((1u << AGES_VSM_PAGE_FLAGS_BITS_PER_HMIP) - 1u)

#define AGES_VSM_FLAG_ANY_UNCACHED           (AGES_VSM_FLAG_DYNAMIC_UNCACHED | AGES_VSM_FLAG_STATIC_UNCACHED)
#define AGES_VSM_FLAG_AUX_MASK               (AGES_VSM_FLAG_DETAIL_GEOMETRY | AGES_VSM_FLAG_PRIMARY_REQUEST | AGES_VSM_FLAG_SECONDARY_REQUEST)
// Flags in this subset are tested non-exclusively (pass if any in the mask is set).
#define AGES_VSM_FLAG_TEST_ANY_MASK          (AGES_VSM_FLAG_ANY_UNCACHED | AGES_VSM_FLAG_ALLOCATED)
// Flags in this subset are tested exclusively (pass if all in the mask are set).
#define AGES_VSM_FLAG_TEST_ALL_MASK          (AGES_VSM_FLAG_DETAIL_GEOMETRY | AGES_VSM_FLAG_PRIMARY_REQUEST | AGES_VSM_FLAG_SECONDARY_REQUEST)

// Stored only in the physical page metadata; must be above the AGES_VSM_FLAG_* bits.
// These are NOT valid for hierarchical flag lookups.
#define AGES_VSM_EXTENDED_FLAG_DYNAMIC_INITIALIZED     (1u << 6)
#define AGES_VSM_EXTENDED_FLAG_STATIC_INITIALIZED      (1u << 7)
#define AGES_VSM_EXTENDED_FLAG_DYNAMIC_DIRTY           (1u << 8)
#define AGES_VSM_EXTENDED_FLAG_STATIC_DIRTY            (1u << 9)
#define AGES_VSM_EXTENDED_FLAG_INVALIDATE_DYNAMIC      (1u << 10)
#define AGES_VSM_EXTENDED_FLAG_INVALIDATE_STATIC       (1u << 11)
#define AGES_VSM_EXTENDED_FLAG_VIEW_UNCACHED           (1u << 12)
#define AGES_VSM_EXTENDED_FLAG_UNREFERENCED            (1u << 13)
// Forces a page to count as cached even if an UNCACHED flag is set: considered
// during rendering and culling, but not cleared, drawn or merged this frame.
#define AGES_VSM_EXTENDED_FLAG_FORCE_CACHED            (1u << 14)
// Invalidated under a per-frame budget; the flag stays until processed.
#define AGES_VSM_EXTENDED_FLAG_DEFERRED_INVALIDATION   (1u << 15)

#define AGES_VSM_EXTENDED_FLAG_ANY_INITIALIZED (AGES_VSM_EXTENDED_FLAG_DYNAMIC_INITIALIZED | AGES_VSM_EXTENDED_FLAG_STATIC_INITIALIZED)
#define AGES_VSM_EXTENDED_FLAG_ANY_DIRTY       (AGES_VSM_EXTENDED_FLAG_DYNAMIC_DIRTY | AGES_VSM_EXTENDED_FLAG_STATIC_DIRTY)
#define AGES_VSM_EXTENDED_FLAG_ANY_INVALIDATED (AGES_VSM_EXTENDED_FLAG_INVALIDATE_DYNAMIC | AGES_VSM_EXTENDED_FLAG_INVALIDATE_STATIC)

uint AgesVsmCalcLog2LevelDimsPages(uint level)
{
    return AGES_VSM_LOG2_LEVEL0_DIM_PAGES - level;
}

uint AgesVsmCalcLevelDimsPages(uint level)
{
    return 1u << AgesVsmCalcLog2LevelDimsPages(level);
}

uint AgesVsmCalcLevelDimsTexels(uint level)
{
    return uint(AGES_VSM_VIRTUAL_RESOLUTION) >> level;
}

uint2 AgesVsmCalcLevelOffsets(uint mipLevel)
{
    uint2 result = uint2(0u, 0u);
    if (mipLevel > 0u)
    {
        // The mip tail sits below level 0 so the x coordinate wraps on powers of two.
        result.y += AGES_VSM_LEVEL0_DIM_PAGES;
        uint maxMask = (1u << (AGES_VSM_MAX_MIP_LEVELS - 1)) - 1u;
        uint startBit = AGES_VSM_MAX_MIP_LEVELS - mipLevel;
        result.x += maxMask & (maxMask << startBit);
    }
    return result;
}

struct AgesVsmLevelOffset
{
    bool  isSinglePageSm;
    uint2 levelTexelOffset;

    uint GetPacked()
    {
        return (levelTexelOffset.x << 16u) | levelTexelOffset.y;
    }
};

AgesVsmLevelOffset AgesVsmUnpackLevelOffset(uint packedLevelOffset)
{
    AgesVsmLevelOffset result;
    result.levelTexelOffset.x = packedLevelOffset >> 16u;
    result.levelTexelOffset.y = packedLevelOffset & 0xFFFFu;
    // Single-page maps live in the reserved region at the page table origin.
    result.isSinglePageSm = all(result.levelTexelOffset < uint2(AGES_VSM_SINGLE_PAGE_REGION_WIDTH, AGES_VSM_LEVEL0_DIM_PAGES));
    return result;
}

// Offset of a mip-level page table given a shadow map and a level.
AgesVsmLevelOffset AgesVsmCalcPageTableLevelOffset(AgesVsmHandle handle, uint mipLevel)
{
    AgesVsmLevelOffset result;
    result.isSinglePageSm = handle.IsSinglePage();
    if (result.isSinglePageSm)
    {
        result.levelTexelOffset.y = handle.id >> AGES_VSM_LOG2_SINGLE_PAGE_REGION_WIDTH;
        result.levelTexelOffset.x = handle.id & AGES_VSM_LOG2_SINGLE_PAGE_REGION_MASK;
    }
    else
    {
        // Skip the entries reserved for the single-page region.
        uint fullId = uint(handle.id - AGES_VSM_MAX_SINGLE_PAGE_MAPS) + AGES_VSM_PAGE_TABLE_FULL_SHADOW_MAP_OFFSET;
        result.levelTexelOffset.y = (fullId >> AgesVsmPageTableRowShift()) * AGES_VSM_PAGE_TABLE_TEX2D_SIZE_Y;
        result.levelTexelOffset.x = (fullId & AgesVsmPageTableRowMask()) * AGES_VSM_PAGE_TABLE_TEX2D_SIZE_X;
        result.levelTexelOffset += AgesVsmCalcLevelOffsets(mipLevel);
    }
    return result;
}

AgesVsmLevelOffset AgesVsmCalcPageTableLevelOffset(int vsmId, uint mipLevel)
{
    return AgesVsmCalcPageTableLevelOffset(AgesVsmMakeHandle(uint(vsmId)), mipLevel);
}

// Offset of one page in the global page table.
struct AgesVsmPageOffset
{
    uint2 texelAddress;

    uint2 GetResourceAddress() { return texelAddress; }
    uint  GetPacked()          { return (texelAddress.x << 16u) | texelAddress.y; }
};

AgesVsmPageOffset AgesVsmUnpackPageOffset(uint packedOffset)
{
    AgesVsmPageOffset result;
    result.texelAddress.x = packedOffset >> 16u;
    result.texelAddress.y = packedOffset & 0xFFFFu;
    return result;
}

AgesVsmPageOffset AgesVsmCalcPageOffset(AgesVsmLevelOffset levelOffset, uint level, uint2 pageAddress)
{
    AgesVsmPageOffset result;
    result.texelAddress = levelOffset.levelTexelOffset;
    if (!levelOffset.isSinglePageSm)
        result.texelAddress += pageAddress;
    return result;
}

AgesVsmPageOffset AgesVsmCalcPageOffset(AgesVsmHandle handle, uint level, uint2 pageAddress)
{
    return AgesVsmCalcPageOffset(AgesVsmCalcPageTableLevelOffset(handle, level), level, pageAddress);
}

AgesVsmPageOffset AgesVsmCalcPageOffset(int vsmId, uint level, uint2 pageAddress)
{
    return AgesVsmCalcPageOffset(AgesVsmMakeHandle(uint(vsmId)), level, pageAddress);
}

bool AgesVsmIsPageAddressValid(int2 pageAddress, uint level)
{
    return all(pageAddress >= 0) && all(pageAddress < int(AgesVsmCalcLevelDimsPages(level)));
}

// Linearise a physical page address.
uint AgesVsmPhysicalPageAddressToIndex(uint2 physicalPageAddress)
{
    return (physicalPageAddress.y << AgesVsmPhysicalPageRowShift()) + physicalPageAddress.x;
}

uint2 AgesVsmPhysicalIndexToPageAddress(uint pageIndex)
{
    uint2 pageAddress;
    pageAddress.x = pageIndex & AgesVsmPhysicalPageRowMask();
    pageAddress.y = pageIndex >> AgesVsmPhysicalPageRowShift();
    return pageAddress;
}

// Page table entry:
//   [0:9]   physical page address x
//   [10:19] physical page address y
//   [20:25] LOD offset
//   [29]    secondary request
//   [30]    this LOD valid for rendering
//   [31]    any LOD valid
struct AgesVsmPhysicalPage
{
    uint2 physicalAddress;
    uint  lodOffset;                  // 0 = mapped at this level; 1 = next coarser level, etc.
    bool  isAnyLodValid;
    bool  isSecondaryRequest;
    bool  isThisLodValidForRendering;
    bool  isThisLodValid;             // isAnyLodValid && lodOffset == 0
};

#define AGES_VSM_PHYSICAL_PAGE_SECONDARY_REQUEST_FLAG    0x20000000u
#define AGES_VSM_PHYSICAL_PAGE_VALID_FOR_RENDERING_FLAG  0x40000000u
#define AGES_VSM_PHYSICAL_PAGE_ANY_MIP_VALID_FLAG        0x80000000u
#define AGES_VSM_PHYSICAL_PAGE_INVALID                   0x00000000u

uint AgesVsmEncodePageTable(uint2 physicalAddress, bool isValidForRendering, bool isSecondaryRequest)
{
    return (physicalAddress.y << 10)
        | (physicalAddress.x)
        | (isValidForRendering
               ? (AGES_VSM_PHYSICAL_PAGE_ANY_MIP_VALID_FLAG | AGES_VSM_PHYSICAL_PAGE_VALID_FOR_RENDERING_FLAG)
               : AGES_VSM_PHYSICAL_PAGE_ANY_MIP_VALID_FLAG)
        | (isSecondaryRequest ? AGES_VSM_PHYSICAL_PAGE_SECONDARY_REQUEST_FLAG : 0u);
}

uint AgesVsmEncodePageTable(uint2 physicalAddress, uint lodOffset)
{
    // Hierarchical pointer to a coarser mapped page, so never valid for rendering.
    return AGES_VSM_PHYSICAL_PAGE_ANY_MIP_VALID_FLAG | (lodOffset << 20) | (physicalAddress.y << 10) | physicalAddress.x;
}

AgesVsmPhysicalPage AgesVsmDecodePageTable(uint value)
{
    AgesVsmPhysicalPage result;
    result.physicalAddress = uint2(value & 0x3FFu, (value >> 10u) & 0x3FFu);
    result.lodOffset = (value >> 20u) & 0x3Fu;
    result.isAnyLodValid = (value & AGES_VSM_PHYSICAL_PAGE_ANY_MIP_VALID_FLAG) != 0u;
    result.isSecondaryRequest = (value & AGES_VSM_PHYSICAL_PAGE_SECONDARY_REQUEST_FLAG) != 0u;
    result.isThisLodValidForRendering = (value & AGES_VSM_PHYSICAL_PAGE_VALID_FOR_RENDERING_FLAG) != 0u;
    result.isThisLodValid = result.isAnyLodValid && result.lodOffset == 0u;
    return result;
}

struct AgesVsmPageInfo
{
    uint viewId;
    bool isStaticPage;    // write to the static slice instead of the dynamic one
};

uint AgesVsmPackPageInfo(AgesVsmPageInfo pageInfo)
{
    return pageInfo.viewId | (pageInfo.isStaticPage ? (1u << 16) : 0u);
}

AgesVsmPageInfo AgesVsmUnpackPageInfo(uint packedData)
{
    AgesVsmPageInfo pageInfo;
    pageInfo.viewId = packedData & 0xFFFFu;
    pageInfo.isStaticPage = ((packedData >> 16) & 0x1u) != 0u;
    return pageInfo;
}

uint AgesVsmGetStaticArrayIndex()
{
    return AgesVsmStaticCachedArrayIndex();
}

uint AgesVsmGetHzbArrayIndex(bool useStaticOcclusion)
{
    return useStaticOcclusion ? AgesVsmStaticHzbArrayIndex() : 0u;
}

// 2x2 footprint of a page table, ordered (-,+), (+,+), (+,-), (-,-).
uint4 AgesVsmGatherPageTable(Texture2D<uint> pageTable, uint2 texelCoord, uint hMipLevel)
{
    uint2 texelCoordMip = texelCoord >> hMipLevel;
    uint4 rect = uint4(texelCoordMip, texelCoordMip + uint2(1u, 1u));
    return uint4(
        pageTable.Load(uint3(rect.xw, hMipLevel)),
        pageTable.Load(uint3(rect.zw, hMipLevel)),
        pageTable.Load(uint3(rect.zy, hMipLevel)),
        pageTable.Load(uint3(rect.xy, hMipLevel)));
}

uint4 AgesVsmGatherPageTableRw(RWTexture2D<uint> pageTable, uint2 texelCoord)
{
    uint4 rect = uint4(texelCoord, texelCoord + uint2(1u, 1u));
    return uint4(pageTable[rect.xw], pageTable[rect.zw], pageTable[rect.zy], pageTable[rect.xy]);
}

#ifdef AGES_VSM_BIND_PAGE_FLAGS
AGES_VSM_TEXTURE2D_UINT(_AgesVsmPageFlags);

uint AgesVsmGetPageFlag(AgesVsmPageOffset pageOffset)
{
    return _AgesVsmPageFlags[pageOffset.GetResourceAddress()];
}
#endif // AGES_VSM_BIND_PAGE_FLAGS

#ifdef AGES_VSM_BIND_PAGE_TABLE
AGES_VSM_TEXTURE2D_UINT(_AgesVsmPageTable);

AgesVsmPhysicalPage AgesVsmGetPhysicalPage(AgesVsmPageOffset pageOffset)
{
    return AgesVsmDecodePageTable(_AgesVsmPageTable[pageOffset.GetResourceAddress()]);
}

AgesVsmPhysicalPage AgesVsmVirtualToPhysicalTexelBase(AgesVsmLevelOffset levelOffset, uint level,
                                                     uint2 virtualTexelAddress, inout uint2 physicalTexelAddress)
{
    uint2 virtualPage = virtualTexelAddress >> AGES_VSM_LOG2_PAGE_SIZE;
    AgesVsmPhysicalPage entry = AgesVsmGetPhysicalPage(AgesVsmCalcPageOffset(levelOffset, level, virtualPage));
    physicalTexelAddress = entry.physicalAddress * AGES_VSM_PAGE_SIZE + (virtualTexelAddress & AGES_VSM_PAGE_SIZE_MASK);
    return entry;
}

// True if the page is valid for rendering.
bool AgesVsmVirtualToPhysicalTexelForRendering(AgesVsmLevelOffset levelOffset, uint level,
                                               uint2 virtualTexelAddress, inout uint2 physicalTexelAddress)
{
    return AgesVsmVirtualToPhysicalTexelBase(levelOffset, level, virtualTexelAddress, physicalTexelAddress).isThisLodValidForRendering;
}

// True if the page is valid at all.
bool AgesVsmVirtualToPhysicalTexel(AgesVsmLevelOffset levelOffset, uint level,
                                   uint2 virtualTexelAddress, inout uint2 physicalTexelAddress)
{
    return AgesVsmVirtualToPhysicalTexelBase(levelOffset, level, virtualTexelAddress, physicalTexelAddress).isThisLodValid;
}

bool AgesVsmVirtualToPhysicalTexel(AgesVsmHandle handle, uint level, uint2 virtualTexelAddress,
                                   inout uint2 physicalTexelAddress)
{
    return AgesVsmVirtualToPhysicalTexel(AgesVsmCalcPageTableLevelOffset(handle, level), level, virtualTexelAddress,
                                         physicalTexelAddress);
}

bool AgesVsmVirtualToPhysicalPage(AgesVsmLevelOffset levelOffset, uint level, int2 virtualPageAddress,
                                  inout uint2 physicalPageAddress)
{
    if (!AgesVsmIsPageAddressValid(virtualPageAddress, level))
        return false;

    AgesVsmPhysicalPage entry = AgesVsmGetPhysicalPage(AgesVsmCalcPageOffset(levelOffset, level, uint2(virtualPageAddress)));
    if (entry.isThisLodValid)
        physicalPageAddress = entry.physicalAddress;
    return entry.isThisLodValid;
}

struct AgesVsmPageTranslation
{
    bool   isValid;
    uint   lodOffset;
    uint2  virtualTexelAddress;
    float2 virtualTexelAddressFloat;
    uint2  physicalTexelAddress;
};

// Best-resolution mapped page at a shadow map UV.
AgesVsmPageTranslation AgesVsmShadowVirtualToPhysicalUV(AgesVsmHandle handle, float2 shadowMapUv, uint minMipLevel)
{
    uint2 virtualPage = uint2(shadowMapUv * float(AGES_VSM_LEVEL0_DIM_PAGES));
    AgesVsmPhysicalPage entry =
        AgesVsmGetPhysicalPage(AgesVsmCalcPageOffset(handle, minMipLevel, virtualPage >> minMipLevel));

    AgesVsmPageTranslation result;
    result.isValid = entry.isAnyLodValid;
    result.lodOffset = handle.IsSinglePage() ? uint(AGES_VSM_MAX_MIP_LEVELS - 1) : (entry.lodOffset + minMipLevel);
    result.virtualTexelAddressFloat = shadowMapUv * float(AgesVsmCalcLevelDimsTexels(result.lodOffset));
    result.virtualTexelAddress = uint2(result.virtualTexelAddressFloat);
    result.physicalTexelAddress =
        entry.physicalAddress * AGES_VSM_PAGE_SIZE + (result.virtualTexelAddress & AGES_VSM_PAGE_SIZE_MASK);
    return result;
}
#endif // AGES_VSM_BIND_PAGE_TABLE

#endif // AGES_VSM_PAGE_ACCESS_COMMON_HLSL
