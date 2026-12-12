// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapProjectionCommon.ush
// Original: Engine/Shaders/Shared/VirtualShadowMapDefinitions.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Reading the filterable pool of the prefiltered distant shadows: one shadow
// factor per texel, each physical page stored with a one texel border. The
// original's context struct became functions that take the textures.
#ifndef AGES_VSM_FILTERABLE_HLSL
#define AGES_VSM_FILTERABLE_HLSL

#include "AgesVsmPageAccessCommon.hlsl"
#include "AgesVsmProjectionStructs.hlsl"

#define AGES_VSM_PREFILTERED_PAGE_SIZE (128u + 2u * AGES_VSM_PREFILTERED_DISTANT_BORDER_SIZE)

SamplerState sampler_linear_clamp;

// Bilinear read inside one physical page; inPage is in texels of the page.
float AgesVsmSampleFilterablePage(Texture2D<float> pool, uint2 physicalAddress, float2 inPage)
{
    const float2 texel = float2(physicalAddress * AGES_VSM_PREFILTERED_PAGE_SIZE + AGES_VSM_PREFILTERED_DISTANT_BORDER_SIZE) + inPage;
    return pool.SampleLevel(sampler_linear_clamp, texel * AgesVsmRecFilterablePhysicalPoolSize().xy, 0.0f);
}

// The factor at a level-0 virtual texel of a clipmap level; false when the page
// there holds nothing filtered.
bool AgesVsmSampleFilterable(Texture2D<float> pool, Texture2D<uint> pageTable, AgesVsmHandle handle,
                             float2 virtualTexel, out float factor)
{
    factor = 1.0f;
    if (any(virtualTexel < 0.0f) || any(virtualTexel >= float(AgesVsmCalcLevelDimsTexels(0u))))
        return false;
    const uint2 virtualPage = uint2(virtualTexel) >> AGES_VSM_LOG2_PAGE_SIZE;
    const AgesVsmPhysicalPage page = AgesVsmDecodePageTable(
        pageTable[AgesVsmCalcPageOffset(handle, 0u, virtualPage).texelAddress]);
    if (!page.isSecondaryRequest)
        return false;
    factor = AgesVsmSampleFilterablePage(pool, page.physicalAddress,
                                         virtualTexel - float2(virtualPage << AGES_VSM_LOG2_PAGE_SIZE));
    return true;
}

// The clipmap level (absolute, with the per-level resolution bias) of a point
// given relative to the clipmap origin.
float AgesVsmBiasedClipmapLevel(ByteAddressBuffer projections, AgesVsmHandle handle, AgesVsmProjection base,
                                float3 toOrigin)
{
    float level = log2(dot(toOrigin, toOrigin)) * 0.5f;
    const int biasIndex = max(0, int(level - float(base.clipmapLevel)));
    if (biasIndex < base.clipmapLevelCountRemaining)
        level += AgesVsmDecodeProjection(projections, handle.MakeOffset(biasIndex)).resolutionLodBias;
    else
        level += base.resolutionLodBias;
    return level;
}

#endif // AGES_VSM_FILTERABLE_HLSL
