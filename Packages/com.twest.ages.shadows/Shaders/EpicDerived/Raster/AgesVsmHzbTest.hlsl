// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapPageOverlap.ush
// Original: Engine/Shaders/Private/Nanite/NaniteHZBCull.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Occlusion test of a caster's texel rect against the per-page HZB of this
// frame (IsVisibleMaskedHZB with unmapped pages treated as occluded).
// Includer: AgesVsmPageAccess.hlsl first.
// Changes from the original: the HZB is read with loads instead of gathers; the
// rect is given in virtual texels.
#ifndef AGES_VSM_HZB_TEST_HLSL
#define AGES_VSM_HZB_TEST_HLSL

Texture2DArray<float> _AgesVsmHzb;
StructuredBuffer<uint4> _AgesVsmAllocatedPageRects;

// Level at which an inclusive rect spans at most `footprint` texels per axis.
int AgesVsmMipLevelForRect(int4 rect, int footprint)
{
    const int mipOffset = int(firstbithigh(uint(footprint))) - 1;
    const int2 extent = rect.zw - rect.xy;
    const int2 high = int2(extent.x > 0 ? int(firstbithigh(uint(extent.x))) : -1,
                           extent.y > 0 ? int(firstbithigh(uint(extent.y))) : -1);
    int level = max(max(high.x, high.y) - mipOffset, 0);
    // Alignment can push the rect over one more texel.
    level += any((rect.zw >> level) - (rect.xy >> level) > footprint - 1) ? 1 : 0;
    return level;
}

// Furthest depth of the (at most 4 x 4) HZB texels of an inclusive rect.
float AgesVsmHzbFurthest(int4 texels, int level)
{
    float furthest = 1.0;
    const int2 last = min(texels.zw, texels.xy + 3);
    for (int y = texels.y; y <= last.y; y++)
        for (int x = texels.x; x <= last.x; x++)
            furthest = min(furthest, _AgesVsmHzb.Load(int4(x, y, 0, level)));
    return furthest;
}

// True if something at reversed-Z depth `nearestDepth` covering the inclusive
// virtual texel rect can be in front of the stored depth of any mapped page.
bool AgesVsmIsVisibleHzb(int vsmId, uint mipLevel, uint4 texelRect, float nearestDepth)
{
    int4 hzbTexels = int4(texelRect.xy, max(texelRect.xy, texelRect.zw)) >> 1;
    int level = AgesVsmMipLevelForRect(hzbTexels, 4);
    hzbTexels >>= level;
    // A page is 4 x 4 texels at this level; coarser ones are not usable.
    if (level > int(AGES_VSM_LOG2_PAGE_SIZE) - 3)
    {
        level = int(AGES_VSM_LOG2_PAGE_SIZE) - 3;
        hzbTexels = int4(texelRect.xy, max(texelRect.xy, texelRect.zw)) >> (int(AGES_VSM_LOG2_PAGE_SIZE) - 2);
    }
    const uint shift = uint(int(AGES_VSM_LOG2_PAGE_SIZE) - 1 - level);
    const int pageLast = int((1u << shift) - 1u);

    uint4 pages = texelRect >> AGES_VSM_LOG2_PAGE_SIZE;
    const uint rectMip = vsmId < AGES_VSM_MAX_SINGLE_PAGE_MAPS ? uint(AGES_VSM_MAX_MIP_LEVELS - 1) : mipLevel;
    const uint4 bounds = _AgesVsmAllocatedPageRects[uint(vsmId) * uint(AGES_VSM_MAX_MIP_LEVELS) + rectMip];
    pages = uint4(max(pages.xy, bounds.xy), min(pages.zw, bounds.zw));

    for (uint y = pages.y; y <= pages.w && y < AGES_VSM_LEVEL0_DIM_PAGES; y++)
    {
        for (uint x = pages.x; x <= pages.z && x < AGES_VSM_LEVEL0_DIM_PAGES; x++)
        {
            const AgesVsmPageOffset pageOffset = AgesVsmCalcPageOffset(vsmId, mipLevel, uint2(x, y));
            if (AgesVsmGetPageFlag(pageOffset) == 0u)
                continue;
            const AgesVsmPhysicalPage entry = AgesVsmGetPhysicalPage(pageOffset);
            if (!entry.isThisLodValid)
                continue;
            int4 local = hzbTexels - int4(int2(x, y) << shift, int2(x, y) << shift);
            local = clamp(local, 0, pageLast);
            local += int4(int2(entry.physicalAddress) << shift, int2(entry.physicalAddress) << shift);
            if (nearestDepth >= AgesVsmHzbFurthest(local, level))
                return true;
        }
    }
    return false;
}

#endif // AGES_VSM_HZB_TEST_HLSL
