// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Written by hand in the shape the generator emits (two slabs under a vertical
// operator, plus a texture, a normal map, thin film and fuzz), with a pixel
// entry that uses the whole library. Replace with generated golden text once the
// library has been built.
#include "stub_adapter.hlsl"

#define AGES_MAT_CLOSURES 2
#define AGES_MAT_TEXTURES 2
#include "ages_mat_surface.hlsl"
#include "ages_mat_lighting.hlsl"

void AgesMatBuildSurface(AgesMatInputs IN, uint base, out AgesMatSurface S)
{
    AgesMatLayer s0 = AgesMatLoadLayer(base + 2u);
    const float2 uv0_0 = IN.uv0 * s0.uv.xy + s0.uv.zw;
    s0.diffuseAlbedo *= AGES_MAT_SAMPLE(0, uv0_0).rgb;
    s0.normalTS = AGES_MAT_UNPACK_NORMAL(AGES_MAT_SAMPLE(1, uv0_0));
    AgesMatApplyMetalness(s0);
    float w0 = saturate(s0.coverage);
    float3 t0 = 1.0;
    float a0 = w0;

    AgesMatLayer s1 = AgesMatLoadLayer(base + 11u);
    float w1 = s1.coverage;
    float3 t1 = 1.0;
    float a1 = w1;

    const float m0 = AgesMatShapeMask(AgesMatSlopeValue(IN.normalWS, AGES_MAT_PARAM(base + 1u).xyz, float2(0.0, 1.0)),
                                      AGES_MAT_PARAM(base + 20u));
    const float x0 = AgesMatCoverageNormalMix(w0, w1, m0);
    w1 *= m0;
    t0 *= lerp(float3(1.0, 1.0, 1.0), AgesMatLayerTransmittance(s1, IN), saturate(w1));
    a0 = AgesMatVerticalLayeringInfo(m0 * a1, a0).coverage;

    S.emissive = s0.emissive * t0 * saturate(w0) + s1.emissive * t1 * saturate(w1) + x0 * 0.0;
    S.closures[0] = AgesMatMakeClosure(IN, s0, 30u, w0, t0);
    S.closures[1] = AgesMatMakeClosure(IN, s1, 30u, w1, t1);
    S.closureCount = 2u;
    S.normalWS = S.closures[1].normalWS;
    S.smoothness = 1.0 - S.closures[1].roughness;
    S.opacity = saturate(a0);
    S.alphaCutoff = AGES_MAT_PARAM(base).x;
}

// AGES-ENTRY ps
float4 AgesMatSamplePixel(float4 position : SV_POSITION, float3 normalWS : NORMAL, float2 uv : TEXCOORD0) : SV_Target
{
    AgesMatInputs input;
    input.positionWS = position.xyz;
    input.normalWS = normalize(normalWS);
    input.tangentWS = float4(1.0, 0.0, 0.0, 1.0);
    input.viewDirWS = float3(0.0, 0.0, 1.0);
    input.uv0 = uv;
    input.uv1 = uv;
    input.vertexColor = 1.0;

    AgesMatSurface surface;
    AgesMatBuildSurface(input, 0u, surface);
    const float3 color = surface.emissive + AgesMatEvaluateIndirect(surface, input)
                         + AgesMatEvaluateDirect(surface, input, float3(0.0, 0.0, 1.0), 1.0);
    return float4(color, surface.opacity);
}
