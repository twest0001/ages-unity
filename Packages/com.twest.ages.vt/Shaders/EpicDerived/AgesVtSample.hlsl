// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualTextureCommon.ush (TextureLoadVirtualPageTableInternal, IsValid,
//           VTComputePhysicalUVs)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changed: one 32-bit page table per texture, all layers share the slot, no manual
// trilinear, no fallback value (the caller decides).
#ifndef AGES_VT_SAMPLE_HLSL
#define AGES_VT_SAMPLE_HLSL

#include "AgesVtCommon.hlsl"

// Where to sample the atlases: SampleGrad(sampler, uv, dx, dy) on every layer.
struct AgesVtSampleInfo
{
    bool valid;
    float2 uv;
    float2 dx;
    float2 dy;
    uint level;   // of the page actually resident, for debug views
};

AgesVtSampleInfo AgesVtSample(AgesVtGpuTexture t, float3 positionCR, float3 ddxP, float3 ddyP, float noise)
{
    AgesVtSampleInfo o = (AgesVtSampleInfo)0;
    const AgesVtLookup l = AgesVtComputeLookup(t, positionCR, ddxP, ddyP, 0.0f, noise);
    if (!l.inside || t.bias.w == 0.0f)
        return o;
    const uint level = (uint)clamp(l.level, 0, (int)t.table.z);
    const uint2 page = (uint2)l.pages >> level;
    const uint value = _AgesVtPageTable.Load(int3(page, level));
    if ((value >> 4) == 0u)   // pool slot 0 is never used: unmapped
        return o;
    // level | pool_x << 4 | pool_y << 12: the level of the page actually resident.
    o.level = value & 15u;
    const float scale = 1.0f / (float)(1u << o.level);
    const float2 slot = float2((value >> 4) & 255u, (value >> 12) & 255u);
    const float2 inPage = frac(l.pages * scale);
    o.uv = slot * t.atlas.x + (inPage * t.atlas.y + t.atlas.z);
    o.dx = l.ddxPages * (scale * t.atlas.y);
    o.dy = l.ddyPages * (scale * t.atlas.y);
    o.valid = true;
    return o;
}

#endif
