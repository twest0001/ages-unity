// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapProjectionStructs.ush
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapArray.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The 368-byte projection record. Matrices are stored row by row in the original
// row-vector convention, so positions transform as mul(float4(p, 1), matrix).
// Define AGES_VSM_BIND_PROJECTION to declare _AgesVsmProjection.
#ifndef AGES_VSM_PROJECTION_STRUCTS_HLSL
#define AGES_VSM_PROJECTION_STRUCTS_HLSL

#include "AgesVsmHandle.hlsl"

struct AgesVsmProjection
{
    float4x4 shadowViewToClip;
    float4x4 translatedWorldToShadowUv;
    float4x4 shadowUvToTranslatedWorld;
    float4x4 translatedWorldToShadowUvNormal;

    float3 lightDirection;
    uint   lightType;                       // AGES_VSM_LIGHT_*: 0 directional, 1 point, 2 spot

    float3 preViewTranslationHigh;
    float  lightRadius;
    float3 preViewTranslationLow;
    float  resolutionLodBias;

    float3 clipmapWorldOriginOffset;        // clipmap origin, in shadow translated world
    float  lightSourceRadius;

    int2   clipmapCornerRelativeOffset;
    int    clipmapLevel;                    // absolute level, can be negative
    int    clipmapLevelCountRemaining;      // levels left, relative to this one; -1 if not a clipmap
    uint   clipmapLevelIndex;               // level index relative to the base level

    uint   flags;                           // AGES_VSM_PROJ_FLAG_*
    float  clipmapWpoDisableDistanceSq;
    float  texelDitherScale;
    uint   minMipLevel;                     // local lights only

    int    primaryViewId;
    int    persistentViewId;
    int    lightId;
    float2 dynamicDepthCullRange;

    AgesVsmHandle handle;
    bool isUncached;
    bool isUnreferenced;
    bool isCoarseClipLevel;
    bool hasPrefilteredDistant;
    bool useReceiverMask;
    bool forceCacheDynamicCoarse;
};

#define AGES_VSM_LIGHT_TYPE_DIRECTIONAL 0u
#define AGES_VSM_LIGHT_TYPE_POINT       1u
#define AGES_VSM_LIGHT_TYPE_SPOT        2u

// Byte offsets of fields that are read on their own.
#define AGES_VSM_PSD_OFFSET_LIGHT_TYPE          268u
#define AGES_VSM_PSD_OFFSET_RESOLUTION_LOD_BIAS 300u

float4x4 AgesVsmLoadMatrix(ByteAddressBuffer buffer, uint offset)
{
    return float4x4(asfloat(buffer.Load4(offset)),
                    asfloat(buffer.Load4(offset + 16u)),
                    asfloat(buffer.Load4(offset + 32u)),
                    asfloat(buffer.Load4(offset + 48u)));
}

AgesVsmProjection AgesVsmDecodeProjection(ByteAddressBuffer buffer, AgesVsmHandle handle)
{
    AgesVsmProjection r;
    r.handle = handle;
    const uint base = handle.GetDataIndex() * AGES_VSM_PROJECTION_RECORD_SIZE;

    r.shadowViewToClip = AgesVsmLoadMatrix(buffer, base);
    r.translatedWorldToShadowUv = AgesVsmLoadMatrix(buffer, base + 64u);
    r.shadowUvToTranslatedWorld = AgesVsmLoadMatrix(buffer, base + 128u);
    r.translatedWorldToShadowUvNormal = AgesVsmLoadMatrix(buffer, base + 192u);

    uint4 w = buffer.Load4(base + 256u);
    r.lightDirection = asfloat(w.xyz);
    r.lightType = w.w;
    w = buffer.Load4(base + 272u);
    r.preViewTranslationHigh = asfloat(w.xyz);
    r.lightRadius = asfloat(w.w);
    w = buffer.Load4(base + 288u);
    r.preViewTranslationLow = asfloat(w.xyz);
    r.resolutionLodBias = asfloat(w.w);
    w = buffer.Load4(base + 304u);
    r.clipmapWorldOriginOffset = asfloat(w.xyz);
    r.lightSourceRadius = asfloat(w.w);
    w = buffer.Load4(base + 320u);
    r.clipmapCornerRelativeOffset = asint(w.xy);
    const uint packedLevel = w.z;
    const uint packedView = w.w;
    if (int(packedLevel) != -1)
    {
        r.clipmapLevel = int(packedLevel >> 16u) - AGES_VSM_PACKED_CLIP_LEVEL_BIAS;
        r.clipmapLevelCountRemaining = int(packedLevel & 0xFFu);
        r.clipmapLevelIndex = (packedLevel >> 8u) & 0xFFu;
    }
    else
    {
        r.clipmapLevel = AGES_VSM_PACKED_CLIP_LEVEL_BIAS;
        r.clipmapLevelCountRemaining = -1;
        r.clipmapLevelIndex = 0u;
    }
    r.primaryViewId = int(packedView >> 16u) - 1;
    r.persistentViewId = int(packedView & 0xFFFFu) - 1;

    w = buffer.Load4(base + 336u);
    r.flags = w.x;
    r.clipmapWpoDisableDistanceSq = asfloat(w.y);
    r.texelDitherScale = asfloat(w.z);
    r.minMipLevel = w.w;
    w = buffer.Load4(base + 352u);
    r.lightId = asint(w.x);
    r.dynamicDepthCullRange = asfloat(w.yz);

    r.isUncached = (r.flags & AGES_VSM_PROJ_FLAG_UNCACHED) != 0u;
    r.isUnreferenced = (r.flags & AGES_VSM_PROJ_FLAG_UNREFERENCED) != 0u;
    r.isCoarseClipLevel = (r.flags & AGES_VSM_PROJ_FLAG_IS_COARSE_CLIP_LEVEL) != 0u;
    r.hasPrefilteredDistant = (r.flags & AGES_VSM_PROJ_FLAG_HAS_PREFILTERED_DISTANT) != 0u;
    r.useReceiverMask = (r.flags & AGES_VSM_PROJ_FLAG_USE_RECEIVER_MASK) != 0u;
    r.forceCacheDynamicCoarse = (r.flags & AGES_VSM_PROJ_FLAG_FORCE_CACHE_DYNAMIC_COARSE) != 0u;
    return r;
}

// The point-light face holding a direction from the light. The native library's
// face i looks along (-x, +x, -y, +y, -z, +z)[i]; UE's matrices for virtual maps
// flip view Z, which makes its first face of each pair the positive one.
uint AgesVsmCubeFace(float3 direction)
{
    const float3 a = abs(direction);
    if (a.x >= a.y && a.x >= a.z)
        return direction.x > 0.0f ? 1u : 0u;
    if (a.y > a.z)
        return direction.y > 0.0f ? 3u : 2u;
    return direction.z > 0.0f ? 5u : 4u;
}

// Position in this map's translated world of a world position given in another
// translated world, both pre-view translations split into high and low parts.
float3 AgesVsmRebaseTranslatedWorld(AgesVsmProjection projection, float3 translatedWorld,
                                    float3 fromPreViewTranslationHigh, float3 fromPreViewTranslationLow)
{
    const float3 delta = (projection.preViewTranslationHigh - fromPreViewTranslationHigh)
                       + (projection.preViewTranslationLow - fromPreViewTranslationLow);
    return translatedWorld + delta;
}

#ifdef AGES_VSM_BIND_PROJECTION
AGES_VSM_BYTEBUFFER(_AgesVsmProjection);

AgesVsmProjection AgesVsmGetProjection(AgesVsmHandle handle)
{
    return AgesVsmDecodeProjection(_AgesVsmProjection, handle);
}

AgesVsmProjection AgesVsmGetProjection(uint vsmId)
{
    return AgesVsmDecodeProjection(_AgesVsmProjection, AgesVsmMakeHandle(vsmId));
}
#endif // AGES_VSM_BIND_PROJECTION

#endif // AGES_VSM_PROJECTION_STRUCTS_HLSL
