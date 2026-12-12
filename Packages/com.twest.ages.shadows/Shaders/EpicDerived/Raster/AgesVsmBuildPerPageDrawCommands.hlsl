// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapBuildPerPageDrawCommands.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Per-page draw commands for non-cluster meshes: one visible (instance, view,
// raster window) per drawn instance of an indirect draw.
// Includer: AgesVsmPageAccess.hlsl, the caster math, AgesVsmPageOverlap.hlsl
// and, in the AGES_VSM_HZB variant, AgesVsmHzbTest.hlsl.
// Changes from the original: one flat list of (instance, draw) items instead of
// the instance load balancer; one command per 4 x 4 page raster window instead
// of one 16k viewport; no WPO, receiver mask or dirty-page marking (track B
// marks every uncached page dirty after raster). The HZB test (AGES_VSM_HZB
// variant, AgesVsmHzbTest.hlsl) runs on the instance's whole rect.
#ifndef AGES_VSM_BUILD_PER_PAGE_DRAW_COMMANDS_HLSL
#define AGES_VSM_BUILD_PER_PAGE_DRAW_COMMANDS_HLSL

#define AGES_VSM_INDIRECT_ARGS_NUM_WORDS 5u
#define AGES_VSM_WINDOW_PAGES uint(AGES_VSM_RASTER_WINDOW_PAGES)

StructuredBuffer<AgesVsmRasterView> _AgesVsmRasterViews;
StructuredBuffer<AgesVsmGpuInstance> _AgesVsmInstances;
StructuredBuffer<uint> _AgesVsmDynamicPrimitives;
StructuredBuffer<uint2> _AgesVsmDrawItems;               // instance index, indirect arg index

uint _AgesVsmViewCount;
uint _AgesVsmDrawItemCount;
uint _AgesVsmDrawCount;
uint _AgesVsmVisibleCapacity;
uint _AgesVsmStaticSeparate;

RWStructuredBuffer<uint4> _AgesVsmVisibleInstances;      // packed page info, instance, arg index, 0
RWByteAddressBuffer _AgesVsmVisibleCount;                // word 0 count, word 1 allocated output space
RWByteAddressBuffer _AgesVsmDrawArgs;                    // 5 words per draw
RWStructuredBuffer<uint> _AgesVsmInstanceIdOffsets;      // per draw
RWStructuredBuffer<uint> _AgesVsmTmpInstanceIdOffsets;   // per draw
RWStructuredBuffer<uint> _AgesVsmInstanceIds;
RWStructuredBuffer<uint> _AgesVsmPageInfos;
RWByteAddressBuffer _AgesVsmMeshStats;                   // AGES_VSM_STAT_* words
RWByteAddressBuffer _AgesVsmDispatchArgs;

// AGES_VSM_STAT_MESH_INSTANCES_* of the library header.
#define AGES_VSM_MESH_STAT_TOTAL          6u
#define AGES_VSM_MESH_STAT_DRAWN          7u
#define AGES_VSM_MESH_STAT_HZB_CULLED     8u
#define AGES_VSM_MESH_STAT_PAGE_CULLED    9u
#define AGES_VSM_MESH_STAT_RECT_CULLED    10u
#define AGES_VSM_MESH_STAT_FRUSTUM_CULLED 11u

void AgesVsmMeshStatAdd(uint word, uint value)
{
    if (value != 0u)
        _AgesVsmMeshStats.InterlockedAdd(word * 4u, value);
}

// view index [0:15], static slice [16], window origin in pages x [17:23], y [24:30]
uint AgesVsmPackWindowPageInfo(uint viewIndex, bool isStaticPage, uint2 windowPage)
{
    AgesVsmPageInfo pageInfo;
    pageInfo.viewId = viewIndex;
    pageInfo.isStaticPage = isStaticPage;
    return AgesVsmPackPageInfo(pageInfo) | (windowPage.x << 17) | (windowPage.y << 24);
}

bool AgesVsmWriteCmd(uint packedPageInfo, uint instanceIndex, uint argIndex)
{
    uint offset;
    _AgesVsmVisibleCount.InterlockedAdd(0, 1u, offset);
    if (offset >= _AgesVsmVisibleCapacity)
        return false;
    _AgesVsmVisibleInstances[offset] = uint4(packedPageInfo, instanceIndex, argIndex, 0u);
    return true;
}

bool AgesVsmShouldCacheInstanceAsStatic(uint primitiveIndex, bool viewUncached)
{
    if (viewUncached || _AgesVsmStaticSeparate == 0u)
        return false;
    return ((_AgesVsmDynamicPrimitives[primitiveIndex >> 5] >> (primitiveIndex & 31u)) & 1u) == 0u;
}

[numthreads(1, 1, 1)]
void ClearPerPageDrawCommandsCs()
{
    _AgesVsmVisibleCount.Store2(0, uint2(0u, 0u));
    for (uint i = 0u; i < 32u; i++)
        _AgesVsmMeshStats.Store(i * 4u, 0u);
}

[numthreads(64, 1, 1)]
void CullPerPageDrawCommandsCs(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= _AgesVsmDrawItemCount)
        return;
    const uint2 item = _AgesVsmDrawItems[id.x];
    const AgesVsmGpuInstance instance = _AgesVsmInstances[item.x];
    const uint wanted = AGES_VSM_INSTANCE_VALID | AGES_VSM_INSTANCE_CAST_SHADOW;
    if ((instance.flags & wanted) != wanted)
        return;

    const float3 center = AgesVsmInstanceToWorld(instance, instance.localBoundsCenter);
    const float3 extent = AgesVsmCasterWorldExtent(instance.localToWorld[0], instance.localToWorld[1],
                                                   instance.localToWorld[2], instance.localBoundsExtent);
    const float worldRadius = length(extent);

    uint drawn = 0u, total = 0u, frustumCulled = 0u, rectCulled = 0u, pageCulled = 0u, hzbCulled = 0u;
    for (uint viewIndex = 0u; viewIndex < _AgesVsmViewCount; viewIndex++)
    {
        const AgesVsmRasterView view = _AgesVsmRasterViews[viewIndex];
        const uint mipLevel = AgesVsmViewMipLevel(view);
        const float resolution = float(uint(AGES_VSM_VIRTUAL_RESOLUTION) >> mipLevel);
        const bool cacheAsStatic = AgesVsmShouldCacheInstanceAsStatic(
            instance.primitiveIndex, (view.flags & AGES_VSM_VIEW_FLAG_UNCACHED) != 0u);
        total++;

        const uint4 uncached = AgesVsmUncachedPageRect(view.targetId, mipLevel, cacheAsStatic);
        if (any(uncached.xy > uncached.zw))
        {
            rectCulled++;
            continue;
        }

        float2 lo, hi;
        float nearestDepth;
        if (!AgesVsmCasterBoxTexelsDepth(view, resolution, center, extent, lo, hi, nearestDepth) ||
            any(hi < 0.0) || any(lo > resolution))
        {
            frustumCulled++;
            continue;
        }

        // Texels touched, then the pages of them still to be drawn.
        const int2 texelLo = int2(clamp(floor(lo), 0.0, resolution - 1.0));
        const int2 texelHi = int2(clamp(floor(hi), 0.0, resolution - 1.0));
        const uint2 pageLo = max(uint2(texelLo) >> AGES_VSM_LOG2_PAGE_SIZE, uncached.xy);
        const uint2 pageHi = min(uint2(texelHi) >> AGES_VSM_LOG2_PAGE_SIZE, uncached.zw);
        if (any(pageLo > pageHi))
        {
            rectCulled++;
            continue;
        }

        // Estimated footprint in texels; the bounds radius, not the clipped
        // rect, so it is stable under rotation and edge clipping.
        const float clipScale = length(view.translatedWorldToClip[0].xyz);
        const bool detailGeometry = AgesVsmIsDetailGeometry(cacheAsStatic, false,
                                                            worldRadius * clipScale * resolution);
        const uint flagMask = AgesVsmGetPageFlagMaskForRendering(cacheAsStatic, _AgesVsmStaticSeparate != 0u);
        if (!AgesVsmOverlapsAnyValidPage(view.targetId, mipLevel, uint4(pageLo, pageHi), flagMask, detailGeometry))
        {
            pageCulled++;
            continue;
        }

        // The texels of the pages still to be drawn.
        const uint4 rectTexels = uint4(max(uint2(texelLo), pageLo << AGES_VSM_LOG2_PAGE_SIZE),
                                       min(uint2(texelHi), ((pageHi + 1u) << AGES_VSM_LOG2_PAGE_SIZE) - 1u));
#if AGES_VSM_RECEIVER_MASK
        // Static casters are cached, so they are drawn whether or not a receiver looks.
        if (!cacheAsStatic && (view.flags & AGES_VSM_VIEW_FLAG_RECEIVER_MASK) != 0u &&
            !AgesVsmOverlapsReceiverMask(view.targetId, mipLevel, rectTexels))
        {
            pageCulled++;
            continue;
        }
#endif

#if defined(AGES_VSM_HZB)
        // This frame's HZB holds only occluders that are in the pages already,
        // so every mapped page can be used, cached or not.
        if (!AgesVsmIsVisibleHzb(view.targetId, mipLevel, rectTexels, nearestDepth))
        {
            hzbCulled++;
            continue;
        }
#endif

        for (uint y = pageLo.y; y <= pageHi.y; y += AGES_VSM_WINDOW_PAGES)
        {
            for (uint x = pageLo.x; x <= pageHi.x; x += AGES_VSM_WINDOW_PAGES)
            {
                const uint4 window = uint4(x, y, min(x + AGES_VSM_WINDOW_PAGES - 1u, pageHi.x),
                                           min(y + AGES_VSM_WINDOW_PAGES - 1u, pageHi.y));
                if (!AgesVsmOverlapsAnyValidPage(view.targetId, mipLevel, window, flagMask, detailGeometry))
                    continue;
                if (AgesVsmWriteCmd(AgesVsmPackWindowPageInfo(viewIndex, cacheAsStatic, uint2(x, y)), item.x, item.y))
                    drawn++;
            }
        }
    }

    // Instances per indirect draw; also sizes the compact id ranges below.
    if (drawn != 0u)
        _AgesVsmDrawArgs.InterlockedAdd((item.y * AGES_VSM_INDIRECT_ARGS_NUM_WORDS + 1u) * 4u, drawn);

    AgesVsmMeshStatAdd(AGES_VSM_MESH_STAT_TOTAL, total);
    AgesVsmMeshStatAdd(AGES_VSM_MESH_STAT_DRAWN, drawn);
    AgesVsmMeshStatAdd(AGES_VSM_MESH_STAT_FRUSTUM_CULLED, frustumCulled);
    AgesVsmMeshStatAdd(AGES_VSM_MESH_STAT_RECT_CULLED, rectCulled);
    AgesVsmMeshStatAdd(AGES_VSM_MESH_STAT_PAGE_CULLED, pageCulled);
    AgesVsmMeshStatAdd(AGES_VSM_MESH_STAT_HZB_CULLED, hzbCulled);
}

// Runs once the per-draw counts are final.
[numthreads(64, 1, 1)]
void AllocateCommandInstanceOutputSpaceCs(uint3 id : SV_DispatchThreadID)
{
    const uint argIndex = id.x;
    if (argIndex >= _AgesVsmDrawCount)
        return;
    const uint count = _AgesVsmDrawArgs.Load((argIndex * AGES_VSM_INDIRECT_ARGS_NUM_WORDS + 1u) * 4u);
    uint offset = 0u;
    if (count > 0u)
        _AgesVsmVisibleCount.InterlockedAdd(4, count, offset);
    _AgesVsmInstanceIdOffsets[argIndex] = offset;
    _AgesVsmTmpInstanceIdOffsets[argIndex] = offset;
}

[numthreads(1, 1, 1)]
void WriteOutputDispatchArgsCs()
{
    const uint count = min(_AgesVsmVisibleCount.Load(0), _AgesVsmVisibleCapacity);
    _AgesVsmDispatchArgs.Store3(0, uint3((count + 63u) / 64u, 1u, 1u));
}

[numthreads(64, 1, 1)]
void OutputCommandInstanceListsCs(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= min(_AgesVsmVisibleCount.Load(0), _AgesVsmVisibleCapacity))
        return;
    const uint4 command = _AgesVsmVisibleInstances[id.x];
    uint offset;
    InterlockedAdd(_AgesVsmTmpInstanceIdOffsets[command.z], 1u, offset);
    _AgesVsmInstanceIds[offset] = command.y;
    _AgesVsmPageInfos[offset] = command.x;
}

#endif // AGES_VSM_BUILD_PER_PAGE_DRAW_COMMANDS_HLSL
