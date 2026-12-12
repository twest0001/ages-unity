// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapPageManagement.usf
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapPhysicalPageManagement.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Prefiltered distant shadows of the directional light (experimental in the
// original too, off by default). Pages requested at one clipmap level are also
// requested at every coarser one; their depth becomes a blurred shadow factor,
// blended with last frame's, and each level takes in the coarser ones.
// Entry points, in order: AgesVsmPropagateFilterableRequests (before
// allocation); then after rendering AgesVsmSelectFilterablePages,
// AgesVsmFinalizeFilterableArgs, AgesVsmFilterPagesX, AgesVsmFilterPagesY,
// AgesVsmGatherFilterableBorders, AgesVsmMergeFilterablePages and the borders
// again on the result. With
// AGES_VSM_RECEIVER_MASK the requests carry the receiver masks up the levels, and
// history is taken only where last frame had receivers.
#ifndef AGES_VSM_PREFILTERED_DISTANT_HLSL
#define AGES_VSM_PREFILTERED_DISTANT_HLSL

#ifndef AGES_VSM_BIND_PROJECTION
#define AGES_VSM_BIND_PROJECTION
#endif
#ifndef AGES_VSM_BIND_PAGE_TABLE
#define AGES_VSM_BIND_PAGE_TABLE
#endif

#include "Common/AgesVsmFilterable.hlsl"
#include "Common/AgesVsmPerPageDispatch.hlsl"
#include "Common/AgesVsmStats.hlsl"

// Dispatch widths above this wrap into rows.
#define AGES_VSM_FILTER_ARGS_WRAP 32768u
#define AGES_VSM_FILTER_KERNEL_EXT 2
#define AGES_VSM_MERGE_TILE_SIZE 8u
#define AGES_VSM_MERGE_TILES_PER_PAGE 64u

AGES_VSM_BUFFER(AgesVsmPageMetadata, _AgesVsmPageMetadataIn);

// ---- requests -------------------------------------------------------------------
AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmPageRequestFlags);
#if AGES_VSM_RECEIVER_MASK
#include "Common/AgesVsmReceiverMask.hlsl"
AGES_VSM_RWTEXTURE2D_UINT(_AgesVsmReceiverMaskOut);
#endif

// Every requested page of a level also asks for the page covering it at each coarser level.
[numthreads(AGES_VSM_PER_PAGE_THREAD_GROUP_SIZE_XY, AGES_VSM_PER_PAGE_THREAD_GROUP_SIZE_XY, 1)]
void AgesVsmPropagateFilterableRequests(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    AgesVsmPerPageSetup setup = AgesVsmSetupPerPage(dispatchThreadId);
    if (!setup.valid || setup.handle.IsSinglePage())
        return;
    const AgesVsmProjection projection = AgesVsmGetProjection(setup.handle);
    if (projection.lightType != AGES_VSM_LIGHT_TYPE_DIRECTIONAL)
        return;

    const int offsetScale = AGES_VSM_LEVEL0_DIM_PAGES >> 2;
    const uint loopEnd = setup.GetLoopEnd(0u);
    for (uint pageY = setup.loopStart.y; pageY < loopEnd; pageY += setup.loopStride)
    {
        for (uint pageX = setup.loopStart.x; pageX < loopEnd; pageX += setup.loopStride)
        {
            const uint2 page = uint2(pageX, pageY);
            const uint2 entry = AgesVsmCalcPageOffset(setup.handle, 0u, page).texelAddress;
            if (_AgesVsmPageRequestFlags[entry] == 0u)
                continue;
#if AGES_VSM_RECEIVER_MASK
            // The page's mask, one word, goes up with the request.
            uint mask = 0u;
            if (projection.useReceiverMask)
                mask = AgesVsmMipMask8x8(AgesVsmGatherPageTableRw(_AgesVsmReceiverMaskOut, entry * 2u));
#endif

            const int2 basePage = int2(page) - offsetScale * projection.clipmapCornerRelativeOffset;
            for (int offset = 1; offset < projection.clipmapLevelCountRemaining; ++offset)
            {
                const AgesVsmHandle levelHandle = setup.handle.MakeOffset(offset);
                const int2 levelOffset = offsetScale * AgesVsmGetProjection(levelHandle).clipmapCornerRelativeOffset;
                // Position in half pages of the coarser level.
                const int2 halfPage = (basePage + (levelOffset << offset)) >> (offset - 1);
                const int2 levelPage = halfPage >> 1;
                bool unchanged = false;
                if (all(levelPage >= 0) && all(levelPage < int(AGES_VSM_LEVEL0_DIM_PAGES)))
                {
                    const uint2 levelEntry = AgesVsmCalcPageOffset(levelHandle, 0u, uint2(levelPage)).texelAddress;
                    uint previous = 0u;
                    InterlockedOr(_AgesVsmPageRequestFlags[levelEntry],
                                  AGES_VSM_FLAG_SECONDARY_REQUEST | AGES_VSM_FLAG_DETAIL_GEOMETRY, previous);
                    unchanged = (previous & AGES_VSM_FLAG_SECONDARY_REQUEST) != 0u;
#if AGES_VSM_RECEIVER_MASK
                    if (projection.useReceiverMask)
                    {
                        uint previousMask = 0u;
                        InterlockedOr(_AgesVsmReceiverMaskOut[levelEntry * 2u + (uint2(halfPage) & 1u)], mask, previousMask);
                        unchanged = unchanged && previousMask == mask;
                    }
#endif
                }
#if AGES_VSM_RECEIVER_MASK
                mask = AgesVsmMipMask4x4(mask, uint2(halfPage) & 1u);
#endif
                // Whoever set it first carries it further.
                if (unchanged)
                    break;
            }
        }
    }
}

// ---- page selection ------------------------------------------------------------
// The selected pages, with their number in the element past the pool size.
AGES_VSM_RWBUFFER(uint, _AgesVsmFilterablePagesOut);
AGES_VSM_RWBYTEBUFFER(_AgesVsmFilterableArgsOut);

[numthreads(256, 1, 1)]
void AgesVsmSelectFilterablePages(uint physicalPageIndex : SV_DispatchThreadID)
{
    if (physicalPageIndex >= AgesVsmMaxPhysicalPages())
        return;
    const AgesVsmPageMetadata metadata = _AgesVsmPageMetadataIn[physicalPageIndex];
    if ((metadata.flags & AGES_VSM_FLAG_ALLOCATED) == 0u ||
        (metadata.flags & AGES_VSM_EXTENDED_FLAG_UNREFERENCED) != 0u ||
        (metadata.flags & AGES_VSM_FLAG_SECONDARY_REQUEST) == 0u)
        return;
    if (!AgesVsmGetProjection(AgesVsmMakeHandle(metadata.vsmId)).hasPrefilteredDistant)
        return;

    uint slot = 0u;
    _AgesVsmFilterableArgsOut.InterlockedAdd(0, 1u, slot);
    _AgesVsmFilterablePagesOut[slot] = physicalPageIndex;
    AgesVsmStatsInc(AGES_VSM_STAT_PREFILTERED_DISTANT_PAGES);
}

// Three dispatch sizes from the page count: a group per row of every page, a
// group per page, and a group per 16 x 16 texel tile.
[numthreads(1, 1, 1)]
void AgesVsmFinalizeFilterableArgs()
{
    const uint count = _AgesVsmFilterableArgsOut.Load(0);
    const uint3 groups = uint3(count * 128u, count, count * AGES_VSM_MERGE_TILES_PER_PAGE);
    for (uint i = 0u; i < 3u; ++i)
        _AgesVsmFilterableArgsOut.Store3(i * 16u, uint3(min(groups[i], AGES_VSM_FILTER_ARGS_WRAP),
                                                       (groups[i] + AGES_VSM_FILTER_ARGS_WRAP - 1u) / AGES_VSM_FILTER_ARGS_WRAP, 1u));
    _AgesVsmFilterablePagesOut[AgesVsmMaxPhysicalPages()] = count;
}

AGES_VSM_BUFFER(uint, _AgesVsmFilterablePages);

// The page of the item a group works on; false past the end of a wrapped row.
bool AgesVsmFilterableItem(uint item, out uint pageIndex)
{
    pageIndex = 0u;
    if (item >= _AgesVsmFilterablePages[AgesVsmMaxPhysicalPages()])
        return false;
    pageIndex = _AgesVsmFilterablePages[item];
    return true;
}

uint AgesVsmFilterGroupIndex(uint3 groupId)
{
    return groupId.x + groupId.y * AGES_VSM_FILTER_ARGS_WRAP;
}

// The physical page mapped at a level-0 virtual page, if there is one; with
// filteredOnly, only one the filter has written this frame.
bool AgesVsmMappedPage(AgesVsmHandle handle, int2 virtualPage, bool filteredOnly, inout uint2 physicalAddress)
{
    if (any(virtualPage < 0) || any(virtualPage >= int(AGES_VSM_LEVEL0_DIM_PAGES)))
        return false;
    const AgesVsmPhysicalPage page = AgesVsmDecodePageTable(
        _AgesVsmPageTable[AgesVsmCalcPageOffset(handle, 0u, uint2(virtualPage)).texelAddress]);
    const bool usable = page.isThisLodValid && (!filteredOnly || page.isSecondaryRequest);
    if (usable)
        physicalAddress = page.physicalAddress;
    return usable;
}

// ---- separable blur ------------------------------------------------------------
// A line of a page plus the neighbouring texels the filter reaches.
groupshared float s_AgesVsmFilterLine[128 + 2 * AGES_VSM_FILTER_KERNEL_EXT];

float AgesVsmBlurLine(uint at)
{
    // 1 4 6 4 1 over 16.
    return (s_AgesVsmFilterLine[at] + s_AgesVsmFilterLine[at + 4u]
            + 4.0f * (s_AgesVsmFilterLine[at + 1u] + s_AgesVsmFilterLine[at + 3u])
            + 6.0f * s_AgesVsmFilterLine[at + 2u]) * (1.0f / 16.0f);
}

// The first four threads fetch the two texels past each end of the line: from the
// neighbouring page along `axis`, or a repeat of the page's own edge. Call after
// the line itself is in group memory. Returns whether to load `sourceTexel`.
bool AgesVsmBorderTexel(uint threadIndex, AgesVsmHandle handle, uint2 virtualPage, uint rowOrColumn, int2 axis,
                        bool filteredOnly, out uint2 sourceTexel, out uint lineIndex)
{
    sourceTexel = uint2(0u, 0u);
    lineIndex = 0u;
    if (threadIndex >= uint(AGES_VSM_FILTER_KERNEL_EXT * 2))
        return false;

    const uint side = threadIndex / uint(AGES_VSM_FILTER_KERNEL_EXT);
    const uint texel = threadIndex % uint(AGES_VSM_FILTER_KERNEL_EXT);
    lineIndex = texel + uint(128 + AGES_VSM_FILTER_KERNEL_EXT) * side;

    uint2 physicalAddress = uint2(0u, 0u);
    if (!AgesVsmMappedPage(handle, int2(virtualPage) + axis * (int(side << 1) - 1), filteredOnly, physicalAddress))
    {
        s_AgesVsmFilterLine[lineIndex] = s_AgesVsmFilterLine[AGES_VSM_FILTER_KERNEL_EXT + 127u * side];
        return false;
    }
    uint2 offset = uint2((128u - uint(AGES_VSM_FILTER_KERNEL_EXT)) * (1u - side) + texel, rowOrColumn);
    if (axis.y != 0)
        offset = offset.yx;
    sourceTexel = (physicalAddress << AGES_VSM_LOG2_PAGE_SIZE) + offset;
    return true;
}

Texture2DArray<uint> _AgesVsmPhysicalPool;
[[vk::image_format("r8")]] RWTexture2D<float> _AgesVsmFilterablePoolOut;     // read back by the border pass

float AgesVsmFilterOcclusion(uint2 texel, float testDepth)
{
    // Nearer to the light than the test depth (reversed depth) means shadowed.
    return asfloat(_AgesVsmPhysicalPool.Load(uint4(texel, 0u, 0u))) > testDepth ? 0.0f : 1.0f;
}

// Depth to occlusion and the horizontal pass, into a pool laid out like the physical one.
[numthreads(128, 1, 1)]
void AgesVsmFilterPagesX(uint threadIndex : SV_GroupIndex, uint3 groupId : SV_GroupID)
{
    const uint group = AgesVsmFilterGroupIndex(groupId);
    uint pageIndex;
    if (!AgesVsmFilterableItem(group >> AGES_VSM_LOG2_PAGE_SIZE, pageIndex))
        return;

    const AgesVsmPageMetadata metadata = _AgesVsmPageMetadataIn[pageIndex];
    const AgesVsmHandle handle = AgesVsmMakeHandle(metadata.vsmId);
    const float testDepth = AgesVsmGetProjection(handle).dynamicDepthCullRange.x;
    const uint row = group & AGES_VSM_PAGE_SIZE_MASK;
    const uint2 texel = (AgesVsmPhysicalIndexToPageAddress(pageIndex) << AGES_VSM_LOG2_PAGE_SIZE) + uint2(threadIndex, row);

    s_AgesVsmFilterLine[AGES_VSM_FILTER_KERNEL_EXT + threadIndex] = AgesVsmFilterOcclusion(texel, testDepth);
    GroupMemoryBarrierWithGroupSync();
    uint2 sourceTexel;
    uint lineIndex;
    if (AgesVsmBorderTexel(threadIndex, handle, metadata.pageAddress, row, int2(1, 0), false, sourceTexel, lineIndex))
        s_AgesVsmFilterLine[lineIndex] = AgesVsmFilterOcclusion(sourceTexel, testDepth);
    GroupMemoryBarrierWithGroupSync();

    _AgesVsmFilterablePoolOut[texel] = AgesVsmBlurLine(threadIndex);
}

// ---- vertical pass and history ---------------------------------------------------
Texture2D<float> _AgesVsmFilterablePoolIn;

// Last frame's filtered pages (bordered), page table and projections.
Texture2D<float> _AgesVsmPrevFilterablePool;
Texture2D<uint> _AgesVsmPrevPageTable;
ByteAddressBuffer _AgesVsmPrevProjection;
// Indexed by a light's first map this frame: last frame's id plus one, 0 for none.
StructuredBuffer<uint> _AgesVsmFilterablePrevIds;
float _AgesVsmFilterableHistoryBlend;       // 0 when there is no history
#if AGES_VSM_RECEIVER_MASK
// Where last frame's receivers were: only there is its factor worth blending.
Texture2D<uint> _AgesVsmPrevReceiverMask;
uint _AgesVsmHavePrevReceiverMask;
#endif

// Last frame's factor at the world position of a texel of this frame.
bool AgesVsmSampleHistory(AgesVsmHandle prevBase, AgesVsmProjection projection, float3 shadowTranslatedWorld, out float factor)
{
    factor = 1.0f;
    const AgesVsmProjection base = AgesVsmDecodeProjection(_AgesVsmPrevProjection, prevBase);
    const float3 toOrigin = AgesVsmRebaseTranslatedWorld(base, shadowTranslatedWorld,
        projection.preViewTranslationHigh, projection.preViewTranslationLow) - base.clipmapWorldOriginOffset;
    const float level = AgesVsmBiasedClipmapLevel(_AgesVsmPrevProjection, prevBase, base, toOrigin);
    const int clipmapIndex = max(0, int(floor(level)) - base.clipmapLevel);
    if (clipmapIndex >= base.clipmapLevelCountRemaining)
        return false;

    const AgesVsmHandle handle = prevBase.MakeOffset(clipmapIndex);
    const AgesVsmProjection levelProjection = AgesVsmDecodeProjection(_AgesVsmPrevProjection, handle);
    const float2 uv = mul(float4(toOrigin + levelProjection.clipmapWorldOriginOffset, 1.0f),
                          levelProjection.translatedWorldToShadowUv).xy;
    const float2 virtualTexel = uv * float(AgesVsmCalcLevelDimsTexels(0u));
#if AGES_VSM_RECEIVER_MASK
    if (_AgesVsmHavePrevReceiverMask != 0u && levelProjection.useReceiverMask)
    {
        if (any(virtualTexel < 0.0f) || any(virtualTexel >= float(AgesVsmCalcLevelDimsTexels(0u))))
            return false;
        const uint2 address = uint2(virtualTexel);
        const uint2 entry = AgesVsmCalcPageOffset(handle, 0u, address >> AGES_VSM_LOG2_PAGE_SIZE).texelAddress;
        if ((_AgesVsmPrevReceiverMask[AgesVsmReceiverMaskWord(entry * 2u, address)] & AgesVsmReceiverMaskBit(address)) == 0u)
            return false;
    }
#endif
    return AgesVsmSampleFilterable(_AgesVsmPrevFilterablePool, _AgesVsmPrevPageTable, handle,
                                   virtualTexel, factor);
}

// The vertical pass, blended with history, into the bordered pool.
[numthreads(128, 1, 1)]
void AgesVsmFilterPagesY(uint threadIndex : SV_GroupIndex, uint3 groupId : SV_GroupID)
{
    const uint group = AgesVsmFilterGroupIndex(groupId);
    uint pageIndex;
    if (!AgesVsmFilterableItem(group >> AGES_VSM_LOG2_PAGE_SIZE, pageIndex))
        return;

    const AgesVsmPageMetadata metadata = _AgesVsmPageMetadataIn[pageIndex];
    const AgesVsmHandle handle = AgesVsmMakeHandle(metadata.vsmId);
    const uint column = group & AGES_VSM_PAGE_SIZE_MASK;
    const uint2 physicalAddress = AgesVsmPhysicalIndexToPageAddress(pageIndex);
    const uint2 texel = (physicalAddress << AGES_VSM_LOG2_PAGE_SIZE) + uint2(column, threadIndex);

    s_AgesVsmFilterLine[AGES_VSM_FILTER_KERNEL_EXT + threadIndex] = _AgesVsmFilterablePoolIn[texel];
    GroupMemoryBarrierWithGroupSync();
    uint2 sourceTexel;
    uint lineIndex;
    if (AgesVsmBorderTexel(threadIndex, handle, metadata.pageAddress, column, int2(0, 1), true, sourceTexel, lineIndex))
        s_AgesVsmFilterLine[lineIndex] = _AgesVsmFilterablePoolIn[sourceTexel];
    GroupMemoryBarrierWithGroupSync();

    float factor = AgesVsmBlurLine(threadIndex);

    if (_AgesVsmFilterableHistoryBlend > 0.0f)
    {
        const AgesVsmProjection projection = AgesVsmGetProjection(handle);
        const uint baseId = metadata.vsmId - projection.clipmapLevelIndex;
        const int prevBaseId = int(_AgesVsmFilterablePrevIds[baseId]) - 1;
        if (prevBaseId >= 0)
        {
            const uint2 virtualTexel = metadata.pageAddress * 128u + uint2(column, threadIndex);
            const float2 uv = (float2(virtualTexel) + 0.5f) / float(AgesVsmCalcLevelDimsTexels(0u));
            const float depth = (projection.dynamicDepthCullRange.x + projection.dynamicDepthCullRange.y) * 0.5f;
            const float4 world = mul(float4(uv, depth, 1.0f), projection.shadowUvToTranslatedWorld);

            float previous;
            if (AgesVsmSampleHistory(AgesVsmMakeHandle(uint(prevBaseId)), projection, world.xyz / world.w, previous))
            {
                float delta = (factor - previous) * (1.0f - _AgesVsmFilterableHistoryBlend);
                // At least one step of the 8 bit pool, or history would stick.
                if (abs(delta) < 1.0f / 255.0f)
                    delta = sign(delta) / 255.0f;
                factor = saturate(previous + delta);
            }
        }
    }

    _AgesVsmFilterablePoolOut[physicalAddress * AGES_VSM_PREFILTERED_PAGE_SIZE + uint2(column, threadIndex)
                              + AGES_VSM_PREFILTERED_DISTANT_BORDER_SIZE] = factor;
}

// ---- borders -------------------------------------------------------------------
// Where the border texel(s) in direction `step` of a page are, and where they come from.
void AgesVsmMapBorder(AgesVsmHandle handle, int2 step, uint2 physicalAddress, uint2 virtualPage,
                      out uint2 destination, out uint2 source)
{
    const uint2 offset = uint2(max(step, 0)) * 127u;
    uint2 sourceAddress = physicalAddress;
    uint2 sourceOffset = offset;      // no neighbour: repeat this page's edge
    if (AgesVsmMappedPage(handle, int2(virtualPage) + step, true, sourceAddress))
        sourceOffset = uint2(max(-step, 0)) * 127u;

    destination = uint2(int2(physicalAddress * AGES_VSM_PREFILTERED_PAGE_SIZE + AGES_VSM_PREFILTERED_DISTANT_BORDER_SIZE + offset) + step);
    source = sourceAddress * AGES_VSM_PREFILTERED_PAGE_SIZE + AGES_VSM_PREFILTERED_DISTANT_BORDER_SIZE + sourceOffset;
}

void AgesVsmCopyBorderEdge(AgesVsmHandle handle, int2 step, uint2 physicalAddress, uint2 virtualPage, uint threadIndex)
{
    uint2 destination;
    uint2 source;
    AgesVsmMapBorder(handle, step, physicalAddress, virtualPage, destination, source);
    const uint2 along = uint2(abs(step.yx)) * threadIndex;
    _AgesVsmFilterablePoolOut[destination + along] = _AgesVsmFilterablePoolOut[source + along];
}

// Sources are inside pages and destinations are borders, so pages can run together.
// Runs on the filtered pool and again on the merged one, whose borders the
// original leaves empty (dark seams when sampled at page edges).
[numthreads(128, 1, 1)]
void AgesVsmGatherFilterableBorders(uint threadIndex : SV_GroupIndex, uint3 groupId : SV_GroupID)
{
    uint pageIndex;
    if (!AgesVsmFilterableItem(AgesVsmFilterGroupIndex(groupId), pageIndex))
        return;

    const AgesVsmPageMetadata metadata = _AgesVsmPageMetadataIn[pageIndex];
    const AgesVsmHandle handle = AgesVsmMakeHandle(metadata.vsmId);
    const uint2 physicalAddress = AgesVsmPhysicalIndexToPageAddress(pageIndex);

    AgesVsmCopyBorderEdge(handle, int2(0, -1), physicalAddress, metadata.pageAddress, threadIndex);
    AgesVsmCopyBorderEdge(handle, int2(0, 1), physicalAddress, metadata.pageAddress, threadIndex);
    AgesVsmCopyBorderEdge(handle, int2(-1, 0), physicalAddress, metadata.pageAddress, threadIndex);
    AgesVsmCopyBorderEdge(handle, int2(1, 0), physicalAddress, metadata.pageAddress, threadIndex);

    if (threadIndex < 4u)
    {
        const int2 step = int2(threadIndex % 2u, threadIndex / 2u) * 2 - 1;
        uint2 destination;
        uint2 source;
        AgesVsmMapBorder(handle, step, physicalAddress, metadata.pageAddress, destination, source);
        _AgesVsmFilterablePoolOut[destination] = _AgesVsmFilterablePoolOut[source];
    }
}

// ---- coarser levels into each level ----------------------------------------------
#define AGES_VSM_MERGE_MAX_LEVELS 32u

groupshared uint s_AgesVsmMergePages[AGES_VSM_MERGE_MAX_LEVELS];    // page table values
groupshared float2 s_AgesVsmMergeBias[AGES_VSM_MERGE_MAX_LEVELS];

[numthreads(AGES_VSM_MERGE_TILE_SIZE, AGES_VSM_MERGE_TILE_SIZE, 1)]
void AgesVsmMergeFilterablePages(uint2 tileThreadId : SV_GroupThreadID, uint3 groupId : SV_GroupID)
{
    const uint group = AgesVsmFilterGroupIndex(groupId);
    uint pageIndex;
    if (!AgesVsmFilterableItem(group / AGES_VSM_MERGE_TILES_PER_PAGE, pageIndex))
        return;

    const AgesVsmPageMetadata metadata = _AgesVsmPageMetadataIn[pageIndex];
    const AgesVsmHandle handle = AgesVsmMakeHandle(metadata.vsmId);
    const AgesVsmProjection projection = AgesVsmGetProjection(handle);

    // A thread writes four texels of its 16 x 16 tile.
    const uint stride = AGES_VSM_MERGE_TILE_SIZE;
    const uint tile = group % AGES_VSM_MERGE_TILES_PER_PAGE;
    const uint2 tileOrigin = uint2(tile % 8u, tile / 8u) * (2u * stride);
    const uint2 inPage = tileOrigin + tileThreadId;
    const uint2 base = AgesVsmPhysicalIndexToPageAddress(pageIndex) * AGES_VSM_PREFILTERED_PAGE_SIZE
                       + inPage + AGES_VSM_PREFILTERED_DISTANT_BORDER_SIZE;

    const int offsetScale = int(AgesVsmCalcLevelDimsTexels(0u) >> 2u);
    const float2 ownOffset = float2(projection.clipmapCornerRelativeOffset * offsetScale);
    const uint levelEnd = min(uint(max(projection.clipmapLevelCountRemaining, 0)), AGES_VSM_MERGE_MAX_LEVELS);

    // Look the coarser pages up once per group, with the threads as the loop.
    const uint lookup = tileThreadId.y * stride + tileThreadId.x + 1u;
    if (levelEnd > 1u)
    {
        if (lookup < levelEnd)
        {
            const AgesVsmHandle sourceHandle = handle.MakeOffset(int(lookup));
            const AgesVsmProjection source = AgesVsmGetProjection(sourceHandle);
            const float scale = 1.0f / float(1u << lookup);
            const float2 bias = float2(source.clipmapCornerRelativeOffset * offsetScale) - ownOffset * scale;
            const float2 sourceTexel = float2(metadata.pageAddress * 128u + tileOrigin) * scale + bias;

            uint value = 0u;
            if (all(sourceTexel >= 0.0f) && all(sourceTexel < float(AgesVsmCalcLevelDimsTexels(0u))))
                value = _AgesVsmPageTable[AgesVsmCalcPageOffset(sourceHandle, 0u,
                    uint2(sourceTexel) >> AGES_VSM_LOG2_PAGE_SIZE).texelAddress];
            s_AgesVsmMergePages[lookup] = value;
            s_AgesVsmMergeBias[lookup] = bias;
        }
        GroupMemoryBarrierWithGroupSync();
    }

    // An initialised page is empty, so it shadows nothing.
    float4 factors = float4(1.0f, 1.0f, 1.0f, 1.0f);
    const uint2 steps[4] = { uint2(0u, 0u), uint2(stride, 0u), uint2(0u, stride), uint2(stride, stride) };
    if ((metadata.flags & AGES_VSM_EXTENDED_FLAG_DYNAMIC_INITIALIZED) == 0u)
        for (uint i = 0u; i < 4u; ++i)
            factors[i] = _AgesVsmFilterablePoolIn[base + steps[i]];

    const float2 ownTexel = float2(metadata.pageAddress * 128u + inPage) + 0.5f;
    for (uint level = 1u; level < levelEnd; ++level)
    {
        const AgesVsmPhysicalPage page = AgesVsmDecodePageTable(s_AgesVsmMergePages[level]);
        // Only pages that were filtered this frame hold factors.
        if (!page.isThisLodValid || !page.isSecondaryRequest)
            continue;
        const AgesVsmPageMetadata sourceMetadata =
            _AgesVsmPageMetadataIn[AgesVsmPhysicalPageAddressToIndex(page.physicalAddress)];
        if ((sourceMetadata.flags & AGES_VSM_EXTENDED_FLAG_DYNAMIC_INITIALIZED) != 0u)
            continue;

        const float scale = 1.0f / float(1u << level);
        const float2 sourceTexel = ownTexel * scale + s_AgesVsmMergeBias[level];
        for (uint i = 0u; i < 4u; ++i)
            factors[i] *= AgesVsmSampleFilterablePage(_AgesVsmFilterablePoolIn, page.physicalAddress,
                                                      fmod(sourceTexel + float2(steps[i]) * scale, 128.0f));
    }

    for (uint i = 0u; i < 4u; ++i)
        _AgesVsmFilterablePoolOut[base + steps[i]] = factors[i];
}

#endif // AGES_VSM_PREFILTERED_DISTANT_HLSL
