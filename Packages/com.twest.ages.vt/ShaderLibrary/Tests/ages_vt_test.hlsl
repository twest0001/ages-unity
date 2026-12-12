// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Entry points that pull in every virtual-texture shader function, for
// scripts/check_vt_shaders.sh. Engines do not include this file.
#include "../../Shaders/EpicDerived/AgesVtSample.hlsl"
#include "../../Shaders/EpicDerived/AgesVtFeedback.hlsl"
#include "../../Shaders/EpicDerived/AgesVtPageTableUpdate.hlsl"
#include "../../Shaders/EpicDerived/AgesVtWritePack.hlsl"

float4 PSSample(float4 position : SV_Position, float3 p : TEXCOORD0) : SV_Target
{
    const AgesVtGpuTexture t = _AgesVtConstants[_AgesVtTextureIndex];
    const AgesVtSampleInfo info = AgesVtSample(t, p, ddx(p), ddy(p), frac(position.x * 0.37f));
    if (!info.valid)
        return 0.0f;
    const float4 s0 = _AgesVtAtlas0.SampleGrad(sampler_linear_clamp_aniso8, info.uv, info.dx, info.dy);
    const float4 s1 = _AgesVtAtlas1.SampleGrad(sampler_linear_clamp_aniso8, info.uv, info.dx, info.dy);
    const AgesVtSurface s = AgesVtUnpack(_AgesVtContents, s0, s1, t.height_unpack.xy);
    return float4(s.baseColor + s.normal * s.roughness, s.height);
}

uint PSFeedback(float4 position : SV_Position, float3 p : TEXCOORD0) : SV_Target
{
    const AgesVtGpuTexture t = _AgesVtConstants[_AgesVtTextureIndex];
    return AgesVtFeedbackWord(t, p, ddx(p), ddy(p), _AgesVtFeedbackMipBias, frac(position.y * 0.37f));
}

struct TableVaryings
{
    float4 positionCS : SV_Position;
    nointerpolation uint value : TEXCOORD0;
};

TableVaryings VSTable(uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID)
{
    TableVaryings o;
    AgesVtPageTableVertex(vertexID, instanceID, o.positionCS, o.value);
    return o;
}

uint PSTable(TableVaryings input) : SV_Target
{
    return input.value;
}

void PSPack(float3 colour : TEXCOORD0, float3 normal : TEXCOORD1, out float4 o0 : SV_Target0,
            out float4 o1 : SV_Target1)
{
    AgesVtSurface s;
    s.baseColor = colour;
    s.roughness = 0.5f;
    s.normal = normal;
    s.opacity = 1.0f;
    s.height = colour.x;
    AgesVtPack(_AgesVtContents, s, o0, o1);
}
