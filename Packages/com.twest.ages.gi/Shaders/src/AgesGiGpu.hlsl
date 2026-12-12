// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. Frame constants and shared helpers of the GI passes. The card,
// clipmap and probe records are in Shaders/Contract/ages_gi_records.hlsl.
// All positions are camera-relative, and the matrices below take them.
#ifndef AGES_GI_GPU_HLSL
#define AGES_GI_GPU_HLSL

#include "../Contract/ages_gi_records.hlsl"

#define AGES_GI_PROBE_SPACING 16     // screen pixels per screen probe
#define AGES_GI_PROBE_RES 8          // directions per screen probe side
#define AGES_GI_CARD_TILE 8
#define AGES_GI_CARDS_PER_CELL 15

struct AgesGiLight
{
    float3 position;
    float range;
    float3 color;       // intensity included
    uint type;          // 0 directional, 1 point, 2 spot
    float3 direction;   // the way the light travels
    float spotCos;
};

float4x4 _AgesGiViewProj;
float4x4 _AgesGiViewProjInv;
float4x4 _AgesGiPrevViewProj;
float4 _AgesGiPlatform;           // x: -1 when texture rows start at the top, else 1
float4 _AgesGiZParams;            // Unity's _ZBufferParams
float4 _AgesGiHzbInfo;            // xy: screen uv to pyramid uv, zw: 1 / pyramid mip 0 size
float4 _AgesGiCameraPosition;     // xyz: 0 (camera-relative space), w: near plane
float4 _AgesGiScreenSize;         // xy: pixels, zw: 1 / pixels
float4 _AgesGiProbeCount;         // xy: screen probes, z: frame index, w: short ray distance
float4 _AgesGiSdfOriginInvExtent[4]; // xyz: minimum corner, w: 1 / extent
float4 _AgesGiSdfInfo;            // x: level count, y: voxels per side
float4 _AgesGiCardGridOrigin;     // xyz: minimum corner, w: cell size
float4 _AgesGiCardGridDims;       // xyz: cells, w: card count
float4 _AgesGiSkyColor;
float4 _AgesGiGroundColor;
float4 _AgesGiLightCount;         // x: lights
float4 _AgesGiSpace;              // xyz: up, w: host units per metre

// A length given in metres, in host units.
float AgesGiMetres(float m) { return m * _AgesGiSpace.w; }

SamplerState AgesGi_point_clamp_sampler;
SamplerState AgesGi_linear_clamp_sampler;

float AgesGiLinearDepth(float deviceDepth) { return 1.0 / (_AgesGiZParams.z * deviceDepth + _AgesGiZParams.w); }

uint AgesGiFrame() { return (uint)_AgesGiProbeCount.z; }

// ---- screen ----

float3 AgesGiWorldFromDepth(float2 uv, float deviceDepth)
{
    float2 ndc = uv * 2 - 1;
    ndc.y *= _AgesGiPlatform.x;
    float4 p = mul(_AgesGiViewProjInv, float4(ndc, deviceDepth, 1));
    return p.xyz / p.w;
}

// xy: uv, z: device depth, w: clip w (view distance for a perspective camera).
float4 AgesGiProject(float4x4 viewProj, float3 world)
{
    float4 c = mul(viewProj, float4(world, 1));
    float3 ndc = c.xyz / c.w;
    ndc.y *= _AgesGiPlatform.x;
    return float4(ndc.xy * 0.5 + 0.5, ndc.z, c.w);
}

bool AgesGiIsSky(float deviceDepth)
{
    return deviceDepth <= 0.0; // reversed Z only
}

// ---- noise ----

uint AgesGiHash(uint3 v)
{
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    v ^= v >> 16;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    return v.x ^ v.y ^ v.z;
}

float2 AgesGiRandom2(uint3 v)
{
    uint h = AgesGiHash(v);
    return float2(h & 0xffffu, h >> 16) / 65536.0;
}

float3 AgesGiSky(float3 dir)
{
    return lerp(_AgesGiGroundColor.rgb, _AgesGiSkyColor.rgb, smoothstep(-0.2, 0.4, dot(dir, _AgesGiSpace.xyz)));
}

#endif // AGES_GI_GPU_HLSL
