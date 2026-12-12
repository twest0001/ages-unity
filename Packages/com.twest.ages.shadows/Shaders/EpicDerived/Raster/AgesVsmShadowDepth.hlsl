// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/ShadowDepthVertexShader.usf
// Original: Engine/Shaders/Private/ShadowDepthPixelShader.usf
// Original: Engine/Shaders/Private/ShadowDepthCommon.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The virtual-shadow-map paths of the shadow depth shaders, for opaque meshes.
// Includer: AgesVsmPageAccess.hlsl (with the pool bound to a pixel-shader UAV
// slot) and the caster math. Changes from the original: the target is a 4 x 4
// page window instead of the 16k map; the virtual address comes from an
// interpolated clip-space position, so the target's orientation does not matter;
// pages not uncached this frame are skipped per pixel.
#ifndef AGES_VSM_SHADOW_DEPTH_HLSL
#define AGES_VSM_SHADOW_DEPTH_HLSL

#define AGES_VSM_WINDOW_TEXELS float(AGES_VSM_RASTER_WINDOW_PAGES * AGES_VSM_PAGE_SIZE)

StructuredBuffer<AgesVsmRasterView> _AgesVsmRasterViews;
StructuredBuffer<AgesVsmGpuInstance> _AgesVsmInstances;
StructuredBuffer<uint> _AgesVsmInstanceIdOffsets;   // per draw
StructuredBuffer<uint> _AgesVsmInstanceIds;
StructuredBuffer<uint> _AgesVsmPageInfos;
uint _AgesVsmDrawIndex;

struct AgesVsmShadowDepthVSToPS
{
    float4 position : SV_Position;
    float3 virtualTexelH : TEXCOORD0;               // virtual texel x, y times w; w
    nointerpolation uint packedPageInfo : TEXCOORD1;
    float4 pageClip : SV_ClipDistance0;             // the uncached page rect
};

// Remaps a shadow map clip position into the raster window at `windowPage`,
// with clip planes at the uncached page bounds.
float4 AgesVsmScaleBiasClipToRasterWindow(AgesVsmRasterView view, float4 positionClip, uint2 windowPage,
                                          bool isStaticPage, out float3 virtualTexelH, out float4 clipPlanes)
{
    const uint mipLevel = AgesVsmViewMipLevel(view);
    const float2 uvH = positionClip.xy * float2(0.5, -0.5) + 0.5 * positionClip.w;
    const float2 texelH = uvH * float(uint(AGES_VSM_VIRTUAL_RESOLUTION) >> mipLevel);
    virtualTexelH = float3(texelH, positionClip.w);

    const uint4 pageRect = AgesVsmUncachedPageRect(view.targetId, mipLevel, isStaticPage);
    clipPlanes.xy = texelH - float2(pageRect.xy * uint(AGES_VSM_PAGE_SIZE)) * positionClip.w;
    clipPlanes.zw = float2((pageRect.zw + 1u) * uint(AGES_VSM_PAGE_SIZE)) * positionClip.w - texelH;

    const float2 windowH = (texelH - float2(windowPage * uint(AGES_VSM_PAGE_SIZE)) * positionClip.w) *
                           (2.0 / AGES_VSM_WINDOW_TEXELS);
    return float4(windowH.x - positionClip.w, positionClip.w - windowH.y, positionClip.z, positionClip.w);
}

AgesVsmShadowDepthVSToPS AgesVsmShadowDepthVS(float3 positionOS, uint instanceId)
{
    const uint slot = _AgesVsmInstanceIdOffsets[_AgesVsmDrawIndex] + instanceId;
    const AgesVsmGpuInstance instance = _AgesVsmInstances[_AgesVsmInstanceIds[slot]];
    const uint packed = _AgesVsmPageInfos[slot];
    const AgesVsmPageInfo pageInfo = AgesVsmUnpackPageInfo(packed);
    const uint2 windowPage = uint2((packed >> 17) & 0x7Fu, (packed >> 24) & 0x7Fu);
    const AgesVsmRasterView view = _AgesVsmRasterViews[pageInfo.viewId];

    const float3 translatedWorld = AgesVsmCasterTranslate(view, AgesVsmInstanceToWorld(instance, positionOS));
    float4 positionClip = AgesVsmTranslatedToClip(view, translatedWorld);

    // Casters in front of a directional map's near plane are flattened onto it.
    if ((view.flags & AGES_VSM_VIEW_FLAG_NEAR_CLIP) == 0u && positionClip.z > positionClip.w)
    {
        positionClip.z = 0.999999;
        positionClip.w = 1.0;
    }

    AgesVsmShadowDepthVSToPS result;
    result.packedPageInfo = packed;
    result.position = AgesVsmScaleBiasClipToRasterWindow(view, positionClip, windowPage, pageInfo.isStaticPage,
                                                         result.virtualTexelH, result.pageClip);
    return result;
}

void AgesVsmShadowDepthPS(float4 svPosition, float3 virtualTexelH, uint packedPageInfo)
{
    const uint2 virtualTexel = uint2(virtualTexelH.xy / virtualTexelH.z);
    const AgesVsmPageInfo pageInfo = AgesVsmUnpackPageInfo(packedPageInfo);
    const AgesVsmRasterView view = _AgesVsmRasterViews[pageInfo.viewId];

    uint3 physical;
    if (AgesVsmVirtualToPhysicalForRaster(view.targetId, AgesVsmViewMipLevel(view), virtualTexel,
                                          pageInfo.isStaticPage, physical))
        AgesVsmWriteDepth(physical, svPosition.z);
}

#endif // AGES_VSM_SHADOW_DEPTH_HLSL
