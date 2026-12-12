// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualTextureMaterial.usf (the uncompressed MRT layouts, PackWorldHeight),
//           VirtualTextureCommon.ush (VirtualTextureUnpack*), GammaCorrectionCommon.ush (sRGB curves)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changed: functions over one surface struct; normals are in the volume's axes.
// BaseColor_Normal_Specular needs a third target and is not here yet.
// Draw with blend One OneMinusSrcAlpha: the values are premultiplied by opacity.
#ifndef AGES_VT_WRITE_PACK_HLSL
#define AGES_VT_WRITE_PACK_HLSL

#include "../../ShaderLibrary/Generated/ages_vt_constants.g.hlsl"

struct AgesVtSurface
{
    float3 baseColor;   // linear; xyz of a Mask4
    float roughness;    // w of a Mask4
    float3 normal;      // along the volume's axis_u, axis_v, axis_up
    float opacity;
    float height;       // packing: 0..1 of the box; unpacked world height: host units along axis_up
};

float3 AgesVtLinearToSrgb(float3 lin)
{
    const float3 low = lin * 12.92f;
    const float3 high = pow(abs(lin), 1.0f / 2.4f) * 1.055f - 0.055f;
    return float3(lin.x < 0.00313067f ? low.x : high.x, lin.y < 0.00313067f ? low.y : high.y,
                  lin.z < 0.00313067f ? low.z : high.z);
}

float3 AgesVtSrgbToLinear(float3 c)
{
    const float3 low = c * (1.0f / 12.92f);
    const float3 high = pow(abs(c) * (1.0f / 1.055f) + 0.0521327f, 2.4f);
    return float3(c.x > 0.04045f ? high.x : low.x, c.y > 0.04045f ? high.y : low.y, c.z > 0.04045f ? high.z : low.z);
}

float2 AgesVtPackNormal(float3 n)
{
    return n.xy * (127.0f / 255.0f) + 127.0f / 255.0f;
}

float3 AgesVtUnpackNormal(float2 packedXY, float packedSignZ)
{
    const float2 xy = packedXY * (255.0f / 127.0f) - 1.0f;
    const float signZ = packedSignZ * 2.0f - 1.0f;
    return float3(xy, sqrt(saturate(1.0f - dot(xy, xy))) * signZ);
}

void AgesVtPack(uint contents, AgesVtSurface s, out float4 o0, out float4 o1)
{
    o0 = 0.0f;
    o1 = 0.0f;
    if (contents == AGES_VT_MATERIAL_BASE_COLOR)
    {
        o0 = float4(s.baseColor, 1.0f) * s.opacity;
    }
    else if (contents == AGES_VT_MATERIAL_BASE_COLOR_NORMAL_ROUGHNESS)
    {
        // Base colour is stored in sRGB in a linear layer; the sign of normal z is not.
        const float2 n = AgesVtPackNormal(s.normal);
        o0 = float4(s.baseColor, 1.0f) * s.opacity;   // layer 0 is an sRGB target: the hardware encodes
        o1 = float4(n.x, s.roughness, n.y, 1.0f) * s.opacity;
    }
    else if (contents == AGES_VT_MATERIAL_MASK4)
    {
        o0 = float4(s.baseColor, 1.0f) * s.opacity;
        o1 = float4(s.roughness, 0.0f, 0.0f, 1.0f) * s.opacity;
    }
    else if (contents == AGES_VT_MATERIAL_WORLD_HEIGHT)
    {
        o0 = float4(saturate(s.height), 0.0f, 0.0f, 1.0f);
    }
    else if (contents == AGES_VT_MATERIAL_DISPLACEMENT)
    {
        o0 = float4(s.height, 0.0f, 0.0f, 1.0f) * s.opacity;
    }
}

// s0, s1: the samples of layers 0 and 1. heightUnpack = ages_vt_gpu_texture.height_unpack.xy.
AgesVtSurface AgesVtUnpack(uint contents, float4 s0, float4 s1, float2 heightUnpack)
{
    AgesVtSurface s;
    s.baseColor = 0.0f;
    s.roughness = 1.0f;
    s.normal = float3(0.0f, 0.0f, 1.0f);
    s.opacity = 1.0f;
    s.height = 0.0f;
    if (contents == AGES_VT_MATERIAL_BASE_COLOR)
    {
        s.baseColor = s0.rgb;   // an sRGB layer: already linear
    }
    else if (contents == AGES_VT_MATERIAL_BASE_COLOR_NORMAL_ROUGHNESS)
    {
        s.baseColor = s0.rgb;   // an sRGB layer: already linear
        s.roughness = s1.g;
        s.normal = AgesVtUnpackNormal(s1.rb, 1.0f);
    }
    else if (contents == AGES_VT_MATERIAL_MASK4)
    {
        s.baseColor = s0.rgb;
        s.roughness = s1.r;
    }
    else if (contents == AGES_VT_MATERIAL_WORLD_HEIGHT)
    {
        s.height = s0.r * heightUnpack.x + heightUnpack.y;
    }
    else if (contents == AGES_VT_MATERIAL_DISPLACEMENT)
    {
        s.height = s0.r;
    }
    return s;
}

#endif
