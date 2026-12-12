// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapFalseColor.ush
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapDebug.usf
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapProjection.usf
// Original: Engine/Shaders/Private/Visualization.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Debug views of one directional light's clipmap, written as colour with
// coverage in alpha (0 = nothing to show). Entry points: AgesVsmDebugScreen
// (per camera pixel), AgesVsmDebugClipmap (the levels' pages seen from the
// light) and AgesVsmDebugPool (the physical pool). Changes from the original:
// one light, a single hard shadow sample for the shading term, and the modes
// from STATIC_DYNAMIC on are our additions.
#ifndef AGES_VSM_DEBUG_VIEW_HLSL
#define AGES_VSM_DEBUG_VIEW_HLSL

#include "ProjectionDirectional.hlsl"

// Added modes (the others are AGES_VSM_VISUALIZE_*).
#define AGES_VSM_VISUALIZE_STATIC_DYNAMIC   (1 << 20)   // which pool slice the depth comes from
#define AGES_VSM_VISUALIZE_PAGE_AGE         (1 << 21)   // frames since the page was last requested

StructuredBuffer<AgesVsmPageMetadata> _AgesVsmPageMetadataIn;
StructuredBuffer<uint4> _AgesVsmAllocatedPageRects;
RWTexture2D<float4> _AgesVsmDebugOutput;
#if AGES_VSM_RECEIVER_MASK
Texture2D<uint> _AgesVsmReceiverMask;
#endif
uint _AgesVsmDebugMode;
uint4 _AgesVsmDebugSize;            // width, height of the output, border in pixels

uint AgesVsmDebugMix(uint hash)
{
    hash ^= hash >> 16;
    hash *= 0x85ebca6bu;
    hash ^= hash >> 13;
    hash *= 0xc2b2ae35u;
    hash ^= hash >> 16;
    return hash;
}

float3 AgesVsmIntToColor(uint index)
{
    const uint hash = AgesVsmDebugMix(index);
    return float3(hash & 255u, (hash >> 8) & 255u, (hash >> 16) & 255u) * (1.0f / 255.0f);
}

float3 AgesVsmVirtualPageColor(uint2 virtualTexelAddress)
{
    const uint2 vPage = virtualTexelAddress >> AGES_VSM_LOG2_PAGE_SIZE;
    return AgesVsmIntToColor(vPage.x + (vPage.y << 10u));
}

float AgesVsmGrayscale(float3 color)
{
    return dot(color, float3(0.299f, 0.587f, 0.114f));
}

float4 AgesVsmCachedPageColor(uint flags)
{
    const bool uncachedDynamic = (flags & AGES_VSM_FLAG_DYNAMIC_UNCACHED) != 0u;
    const bool uncachedStatic = (flags & AGES_VSM_FLAG_STATIC_UNCACHED) != 0u;
    if (uncachedDynamic)
        return uncachedStatic ? float4(1.0f, 0.0f, 0.0f, 0.9f) : float4(0.0f, 0.0f, 1.0f, 0.9f);
    if ((flags & AGES_VSM_EXTENDED_FLAG_FORCE_CACHED) != 0u)
        return float4(0.75f, 1.0f, 0.0f, 0.9f);
    return float4(0.0f, 1.0f, 0.0f, 0.9f);
}

struct AgesVsmDebugSample
{
    float shadowFactor;
    uint  clipmapLevel;
    uint2 virtualTexelAddress;
    uint2 physicalTexelAddress;
    uint  maskedTiles;              // of 64; all of them when the light has no receiver masks
    AgesVsmPageMetadata metadata;
};

float4 AgesVsmDebugColor(AgesVsmDebugSample s)
{
    const uint mode = _AgesVsmDebugMode;
    const uint flags = s.metadata.flags;
    const float3 pageColor = AgesVsmVirtualPageColor(s.virtualTexelAddress);
    const float3 levelColor = AgesVsmIntToColor(s.clipmapLevel);
    const float shadow = s.shadowFactor;

    if (mode == AGES_VSM_VISUALIZE_SHADOW_FACTOR)
        return lerp(float4(0.0f, 0.0f, 0.5f, 1.0f), float4(1.0f, 1.0f, 0.0f, 1.0f), shadow);
    if (mode == AGES_VSM_VISUALIZE_CLIPMAP_OR_MIP)
        return float4(0.8f * levelColor + 0.2f * shadow, 1.0f);
    if (mode == AGES_VSM_VISUALIZE_VIRTUAL_PAGE)
        return float4(0.4f * pageColor + 0.4f * levelColor + 0.2f * shadow, 1.0f);
    if (mode == AGES_VSM_VISUALIZE_CACHED_PAGE)
    {
        const float4 cache = AgesVsmCachedPageColor(flags);
        const bool fullyCached = (flags & (AGES_VSM_FLAG_ANY_UNCACHED | AGES_VSM_EXTENDED_FLAG_FORCE_CACHED)) == 0u;
        const float pageTint = fullyCached ? 0.1f : 0.0f;
        return float4(cache.a * cache.rgb + pageTint * pageColor + 0.1f * shadow, 0.9f);
    }
    if (mode == AGES_VSM_VISUALIZE_DIRTY_PAGE)
    {
        const float3 base = pageColor * 0.4f;
        float3 dirty = base;
        if ((flags & AGES_VSM_EXTENDED_FLAG_STATIC_DIRTY) != 0u)
            dirty.x = 1.0f;
        if ((flags & AGES_VSM_EXTENDED_FLAG_DYNAMIC_DIRTY) != 0u)
            dirty.y = 1.0f;
        return float4(lerp(base, dirty, 0.8f), 1.0f);
    }
    if (mode == AGES_VSM_VISUALIZE_GPU_INVALIDATED_PAGE)
    {
        float3 invalid = float3(0.0f, 0.0f, 0.0f);
        if ((flags & AGES_VSM_EXTENDED_FLAG_INVALIDATE_STATIC) != 0u)
            invalid.x = 1.0f;
        if ((flags & AGES_VSM_EXTENDED_FLAG_INVALIDATE_DYNAMIC) != 0u)
            invalid.y = 1.0f;
        return float4(0.55f * invalid + 0.25f * pageColor + 0.2f * shadow, 1.0f);
    }
    if (mode == AGES_VSM_VISUALIZE_MERGED_PAGE)
    {
        const bool merged = (flags & AGES_VSM_EXTENDED_FLAG_STATIC_DIRTY) != 0u;
        const float3 color = merged ? float3(1.0f, 0.0f, 0.0f) : float3(0.0f, 1.0f, 0.0f);
        return float4(0.55f * color + 0.25f * pageColor + 0.2f * shadow, 1.0f);
    }
    if (mode == AGES_VSM_VISUALIZE_RECEIVER_MASK)
    {
        // Dark for a page no receiver asked for, through red and yellow to white.
        const float t = float(s.maskedTiles) / 64.0f;
        return float4(saturate(float3(3.0f * t, 3.0f * t - 1.0f, 3.0f * t - 2.0f)) + float3(0.0f, 0.0f, 0.15f), 1.0f);
    }
    if (mode == AGES_VSM_VISUALIZE_STATIC_DYNAMIC)
    {
        // After the merge the dynamic slice holds the closest of both; a texel
        // equal to the static slice's comes from a static caster.
        const uint merged = _AgesVsmPhysicalPool.Load(uint4(s.physicalTexelAddress, 0u, 0u));
        const uint staticOnly = AgesVsmStaticCachedArrayIndex() != 0u
            ? _AgesVsmPhysicalPool.Load(uint4(s.physicalTexelAddress, 1u, 0u)) : 0u;
        float3 color = float3(0.25f, 0.25f, 0.25f);                 // nothing drawn here
        if (merged != 0u)
            color = merged == staticOnly ? float3(0.1f, 0.8f, 0.2f) : float3(1.0f, 0.45f, 0.0f);
        return float4(0.75f * color + 0.15f * pageColor + 0.1f * shadow, 1.0f);
    }
    if (mode == AGES_VSM_VISUALIZE_PAGE_AGE)
    {
        const uint age = AgesVsmSceneFrameNumber() - s.metadata.lastRequestedSceneFrameNumber;
        // Green when requested this frame, through yellow, to red after about a second.
        const float t = saturate(log2(1.0f + float(age)) / 6.0f);
        const float3 color = saturate(float3(2.0f * t, 2.0f - 2.0f * t, 0.0f));
        return float4(0.75f * color + 0.15f * pageColor + 0.1f * shadow, 1.0f);
    }
    return float4(0.0f, 0.0f, 0.0f, 0.0f);
}

[numthreads(8, 8, 1)]
void AgesVsmDebugScreen(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const uint2 pixelPos = dispatchThreadId.xy;
    if (any(pixelPos >= _AgesVsmDebugSize.xy))
        return;

    float4 output = float4(0.0f, 0.0f, 0.0f, 0.0f);
    const float deviceZ = _AgesVsmSceneDepth[pixelPos];
    if (deviceZ > 0.0f)
    {
        const float3 translatedWorld = AgesVsmSvPositionToTranslatedWorld(float2(pixelPos) + 0.5f, deviceZ);
        const AgesVsmHandle handle = AgesVsmMakeHandle(_AgesVsmProjectionVsmId);
        const AgesVsmHandle clipmapHandle = AgesVsmGetMappedClipmap(handle, translatedWorld);
        if (clipmapHandle.IsValid())
        {
            const AgesVsmProjection projection = AgesVsmGetProjection(clipmapHandle);
            const float3 shadowTranslatedWorld = AgesVsmRebaseTranslatedWorld(projection, translatedWorld,
                _AgesVsmViewPreViewHigh.xyz, _AgesVsmViewPreViewLow.xyz);
            const float2 uv = mul(float4(shadowTranslatedWorld, 1.0f), projection.translatedWorldToShadowUv).xy;
            const AgesVsmDepthSample depthSample = AgesVsmSampleClipmap(clipmapHandle, uv);
            if (depthSample.valid)
            {
                const AgesVsmPhysicalPage page = AgesVsmGetPhysicalPage(AgesVsmCalcPageOffset(
                    depthSample.handle, 0u, depthSample.virtualTexelAddress >> AGES_VSM_LOG2_PAGE_SIZE));

                const float3 worldNormal = AgesVsmNormalFromDepth(int2(pixelPos), translatedWorld);
                const float3 biased = translatedWorld + worldNormal * AgesVsmGetNormalBiasLength(translatedWorld);

                AgesVsmDebugSample s;
                s.shadowFactor = AgesVsmSampleDirectional(handle, biased, 0.0f, worldNormal);
                s.clipmapLevel = uint(AgesVsmGetProjection(depthSample.handle).clipmapLevel);
                s.virtualTexelAddress = depthSample.virtualTexelAddress;
                s.physicalTexelAddress = page.physicalAddress * uint(AGES_VSM_PAGE_SIZE)
                    + (depthSample.virtualTexelAddress & uint(AGES_VSM_PAGE_SIZE - 1));
                s.maskedTiles = 64u;
#if AGES_VSM_RECEIVER_MASK
                if (AgesVsmGetProjection(depthSample.handle).useReceiverMask)
                {
                    const uint2 mask = AgesVsmCalcPageOffset(depthSample.handle, 0u,
                        depthSample.virtualTexelAddress >> AGES_VSM_LOG2_PAGE_SIZE).texelAddress * 2u;
                    s.maskedTiles = countbits(_AgesVsmReceiverMask[mask] & 0xFFFFu)
                        + countbits(_AgesVsmReceiverMask[mask + uint2(1u, 0u)] & 0xFFFFu)
                        + countbits(_AgesVsmReceiverMask[mask + uint2(0u, 1u)] & 0xFFFFu)
                        + countbits(_AgesVsmReceiverMask[mask + uint2(1u, 1u)] & 0xFFFFu);
                }
#endif
                s.metadata = _AgesVsmPageMetadataIn[AgesVsmPhysicalPageAddressToIndex(page.physicalAddress)];
                output = AgesVsmDebugColor(s);
            }
        }
    }
    _AgesVsmDebugOutput[pixelPos] = output;
}

// The pages of all levels around the clipmap origin, seen from the light,
// coarse levels first so that finer ones draw over them.
float4 AgesVsmDebugClipmapColor(float2 pixelUv, AgesVsmHandle handle)
{
    const AgesVsmProjection base = AgesVsmGetProjection(handle);

    // A zoom that fits the allocated pages of every level.
    float uvScale = 0.0f;
    int lastValidLevel = -1;
    for (int index = base.clipmapLevelCountRemaining - 1; index >= 0; --index)
    {
        const AgesVsmHandle levelHandle = handle.MakeOffset(index);
        const uint4 bounds = _AgesVsmAllocatedPageRects[levelHandle.id * uint(AGES_VSM_MAX_MIP_LEVELS)];
        if (any(bounds.xy > bounds.zw))
            continue;
        const AgesVsmProjection level = AgesVsmGetProjection(levelHandle);
        const float2 origin = mul(float4(level.clipmapWorldOriginOffset, 1.0f), level.translatedWorldToShadowUv).xy;
        const float2 pageCenter = origin * float(AGES_VSM_LEVEL0_DIM_PAGES);
        const float2 extent = max(abs(float2(bounds.xy) - pageCenter), abs(float2(bounds.zw) - pageCenter));
        const float levelScale = (2.0f + max(extent.x, extent.y)) / float(AGES_VSM_LEVEL0_DIM_PAGES / 2);
        if (lastValidLevel < 0)
        {
            uvScale = levelScale;
            lastValidLevel = index;
        }
        else
        {
            uvScale = max(uvScale, levelScale / float(1u << uint(lastValidLevel - index)));
        }
    }

    float4 result = float4(0.0f, 0.0f, 0.0f, 1.0f);
    for (int index = lastValidLevel; index >= 0; --index)
    {
        const AgesVsmHandle levelHandle = handle.MakeOffset(index);
        const AgesVsmProjection level = AgesVsmGetProjection(levelHandle);
        const float2 origin = mul(float4(level.clipmapWorldOriginOffset, 1.0f), level.translatedWorldToShadowUv).xy;
        const int2 vPage = int2(floor(((pixelUv - 0.5f) * uvScale + origin) * float(AGES_VSM_LEVEL0_DIM_PAGES)));
        uvScale *= 2.0f;
        if (any(vPage < 0) || any(vPage >= AGES_VSM_LEVEL0_DIM_PAGES))
            continue;
        const AgesVsmPhysicalPage page =
            AgesVsmGetPhysicalPage(AgesVsmCalcPageOffset(levelHandle, 0u, uint2(vPage)));
        if (page.isThisLodValid)
            result.rgb = lerp(AgesVsmIntToColor(uint(vPage.x) + (uint(vPage.y) << 10u)),
                              AgesVsmIntToColor(uint(level.clipmapLevel)), 0.75f);
    }
    return result;
}

[numthreads(8, 8, 1)]
void AgesVsmDebugClipmap(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const uint2 pixelPos = dispatchThreadId.xy;
    if (any(pixelPos >= _AgesVsmDebugSize.xy))
        return;

    // A square in the top left corner.
    const uint border = _AgesVsmDebugSize.z;
    const uint side = max(min(_AgesVsmDebugSize.x, _AgesVsmDebugSize.y), 2u * border + 1u) - 2u * border;
    float4 output = float4(0.0f, 0.0f, 0.0f, 0.0f);
    if (all(pixelPos >= border) && all(pixelPos < border + side))
        output = AgesVsmDebugClipmapColor((float2(pixelPos - border) + 0.5f) / float(side),
                                          AgesVsmMakeHandle(_AgesVsmProjectionVsmId));
    _AgesVsmDebugOutput[pixelPos] = output;
}

// The physical pool (the slice projection samples), fitted into the output.
// Each page is tinted with its clipmap level or map; the stripes are depth.
[numthreads(8, 8, 1)]
void AgesVsmDebugPool(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const uint2 pixelPos = dispatchThreadId.xy;
    if (any(pixelPos >= _AgesVsmDebugSize.xy))
        return;

    const uint border = _AgesVsmDebugSize.z;
    const float2 poolSize = float2(AgesVsmPhysicalPoolSize());
    const float2 area = float2(max(_AgesVsmDebugSize.xy, 2u * border + 1u) - 2u * border);
    const float texelsPerPixel = max(poolSize.x / area.x, poolSize.y / area.y);
    float4 output = float4(0.0f, 0.0f, 0.0f, 0.0f);
    const float2 texelF = (float2(pixelPos) - float(border) + 0.5f) * texelsPerPixel;
    if (all(texelF >= 0.0f) && all(texelF < poolSize))
    {
        const uint2 texel = uint2(texelF);
        const uint2 pageAddress = texel >> AGES_VSM_LOG2_PAGE_SIZE;
        const AgesVsmPageMetadata metadata =
            _AgesVsmPageMetadataIn[AgesVsmPhysicalPageAddressToIndex(pageAddress)];
        float3 color = float3(0.06f, 0.06f, 0.06f);                 // free
        if ((metadata.flags & AGES_VSM_FLAG_ALLOCATED) != 0u)
        {
            const uint value = _AgesVsmPhysicalPool.Load(uint4(texel, 0u, 0u));
            const float3 tint = AgesVsmIntToColor(metadata.vsmId + 1u);
            // Reversed depth near one half hardly varies: show it in repeating bands.
            color = value != 0u ? (0.35f + 0.65f * frac(asfloat(value) * 4096.0f)) * lerp(float3(1.0f, 1.0f, 1.0f), tint, 0.4f)
                                : 0.25f * tint;
        }
        if (any((texel & uint(AGES_VSM_PAGE_SIZE - 1)) < uint(texelsPerPixel)))
            color *= 0.5f;                                          // page borders
        output = float4(color, 1.0f);
    }
    _AgesVsmDebugOutput[pixelPos] = output;
}

#endif // AGES_VSM_DEBUG_VIEW_HLSL
