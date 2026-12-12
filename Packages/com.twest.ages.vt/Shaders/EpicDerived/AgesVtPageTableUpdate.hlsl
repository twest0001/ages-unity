// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/PageTableUpdate.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changed: 8-byte records of ages_vt_table_write, one quad of 6 vertices per instance,
// 32-bit entries only.
#ifndef AGES_VT_PAGE_TABLE_UPDATE_HLSL
#define AGES_VT_PAGE_TABLE_UPDATE_HLSL

// 1 when row 0 of a render target is at clip-space y = +1 (D3D, Metal, Vulkan
// as most engines set it up); the including shader may define it.
#ifndef AGES_VT_UV_STARTS_AT_TOP
#define AGES_VT_UV_STARTS_AT_TOP 1
#endif

// x = vaddress, y = ptile | vlevel << 16 | vlog_size << 24
StructuredBuffer<uint2> _AgesVtWrites;
uint _AgesVtWriteFirst;
float2 _AgesVtTableSize;   // of mip 0, whatever mip is drawn

uint AgesVtReverseMortonCode2(uint x)
{
    x &= 0x55555555u;
    x = (x ^ (x >> 1)) & 0x33333333u;
    x = (x ^ (x >> 2)) & 0x0f0f0f0fu;
    x = (x ^ (x >> 4)) & 0x00ff00ffu;
    x = (x ^ (x >> 8)) & 0x0000ffffu;
    return x;
}

void AgesVtPageTableVertex(uint vertexID, uint instanceID, out float4 positionCS, out uint value)
{
    const uint2 record = _AgesVtWrites[_AgesVtWriteFirst + instanceID];
    const uint vaddress = record.x;
    const uint vLevel = (record.y >> 16) & 0xffu;
    const uint vSize = 1u << ((record.y >> 24) & 0xffu);
    const uint2 vPage = uint2(AgesVtReverseMortonCode2(vaddress), AgesVtReverseMortonCode2(vaddress >> 1));
    // Two triangles: (0,0) (1,0) (0,1) and (0,1) (1,0) (1,1).
    const uint2 corner = uint2((0x32u >> vertexID) & 1u, (0x2cu >> vertexID) & 1u);
    const float2 uv = (float2)(vPage + vSize * corner) / _AgesVtTableSize;
#if AGES_VT_UV_STARTS_AT_TOP
    positionCS = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, 0.0f, 1.0f);
#else
    positionCS = float4(uv * 2.0f - 1.0f, 0.0f, 1.0f);
#endif
    value = vLevel | ((record.y & 0xffu) << 4) | (((record.y >> 8) & 0xffu) << 12);
}

#endif
