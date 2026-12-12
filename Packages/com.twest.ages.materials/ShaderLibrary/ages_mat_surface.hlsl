// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// ages_mat_surface.hlsl - what the generated AgesMatBuildSurface is written in:
// one working struct per slab, loading, the metalness workflow, masks, and the
// conversion of a slab into a closure. The operators themselves are emitted by
// the generator (src/codegen.cpp) as straight-line code.
#ifndef AGES_MAT_SURFACE_HLSL
#define AGES_MAT_SURFACE_HLSL

#include "ages_mat_contract.hlsl"
#include "ages_mat_math.hlsl"
#include "../Shaders/EpicDerived/ages_mat_brdf_terms.hlsl"
#include "../Shaders/EpicDerived/ages_mat_layering_terms.hlsl"

// One slab while the surface is being built. The first nine float4 mirror
// ages_mat_gpu_slab.
struct AgesMatLayer
{
    float3 diffuseAlbedo;
    float  coverage;
    float3 f0;
    float  roughness;
    float3 f90;
    float  anisotropy;
    float  roughness2;
    float  roughness2Weight;
    float  normalStrength;
    float  occlusion;
    float3 fuzzColor;
    float  fuzzAmount;
    float3 meanFreePath;
    float  fuzzRoughness;
    float3 emissive;
    float  thickness;
    float  metallic;
    float  specular;
    float  filmThickness;
    float  filmIor;
    float4 uv;           // scale, offset
    float3 normalTS;
};

#include "../Shaders/EpicDerived/ages_mat_coat_blend.hlsl"

AgesMatLayer AgesMatLoadLayer(uint at)
{
    AgesMatLayer s;
    float4 p = AGES_MAT_PARAM(at);
    s.diffuseAlbedo = p.rgb;
    s.coverage = p.a;
    p = AGES_MAT_PARAM(at + 1u);
    s.f0 = p.rgb;
    s.roughness = p.a;
    p = AGES_MAT_PARAM(at + 2u);
    s.f90 = p.rgb;
    s.anisotropy = p.a;
    p = AGES_MAT_PARAM(at + 3u);
    s.roughness2 = p.x;
    s.roughness2Weight = p.y;
    s.normalStrength = p.z;
    s.occlusion = p.w;
    p = AGES_MAT_PARAM(at + 4u);
    s.fuzzColor = p.rgb;
    s.fuzzAmount = p.a;
    p = AGES_MAT_PARAM(at + 5u);
    s.meanFreePath = p.rgb;
    s.fuzzRoughness = p.a;
    p = AGES_MAT_PARAM(at + 6u);
    s.emissive = p.rgb;
    s.thickness = p.a;
    p = AGES_MAT_PARAM(at + 7u);
    s.metallic = p.x;
    s.specular = p.y;
    s.filmThickness = p.z;
    s.filmIor = p.w;
    s.uv = AGES_MAT_PARAM(at + 8u);
    s.normalTS = float3(0, 0, 1);
    return s;
}

// Base colour, metallic and specular become diffuse albedo and F0.
void AgesMatApplyMetalness(inout AgesMatLayer s)
{
    const float3 baseColor = s.diffuseAlbedo;
    const float metallic = saturate(s.metallic);
    s.f0 = lerp(AgesMatDielectricSpecularToF0(s.specular).xxx, baseColor, metallic);
    s.diffuseAlbedo = baseColor * (1.0f - metallic);
}

// A blend's mask value after bias, contrast and weight. params = (weight, contrast, bias, -).
float AgesMatShapeMask(float value, float4 params)
{
    const float biased = saturate(value + params.z);
    return saturate((biased - 0.5f) * (1.0f + params.y) + 0.5f) * saturate(params.x);
}

// 0 at slopeRange.x, 1 at slopeRange.y of dot(normal, up).
float AgesMatSlopeValue(float3 normalWS, float3 up, float2 slopeRange)
{
    const float range = slopeRange.y - slopeRange.x;
    return saturate((dot(normalWS, up) - slopeRange.x) / (abs(range) > 0.00001f ? range : 0.00001f));
}

// What gets through a slab lying on top of others, along the view.
float3 AgesMatLayerTransmittance(AgesMatLayer s, AgesMatInputs input)
{
    const float NoV = saturate(abs(dot(input.normalWS, input.viewDirWS)) + 0.00001f);
    const float3 interfaceF = AgesMatF_Schlick(s.f0, s.f90, NoV);
    return AgesMatSlabTransmittance(s.meanFreePath, s.thickness, AgesMatRefractedNoV(s.f0.g, NoV))
           * saturate(1.0f - interfaceF);
}

AgesMatClosure AgesMatMakeClosure(AgesMatInputs input, AgesMatLayer s, uint features, float weight, float3 throughput)
{
    const float3 N = input.normalWS;
    const float3 T = input.tangentWS.xyz;
    const float3 B = cross(N, T) * input.tangentWS.w;
    float3 n = float3(s.normalTS.xy * s.normalStrength, max(s.normalTS.z, 0.0001f));
    n = normalize(n);

    AgesMatClosure c;
    c.normalWS = normalize(T * n.x + B * n.y + N * n.z);
    c.tangentWS = normalize(T - c.normalWS * dot(c.normalWS, T));
    c.diffuseAlbedo = s.diffuseAlbedo;
    c.f0 = s.f0;
    c.f90 = s.f90;
    c.roughness = saturate(s.roughness);
    c.anisotropy = clamp(s.anisotropy, -1.0f, 1.0f);
    c.roughness2 = saturate(s.roughness2);
    c.roughness2Weight = saturate(s.roughness2Weight);
    c.fuzzColor = s.fuzzColor;
    c.fuzzAmount = saturate(s.fuzzAmount);
    c.fuzzRoughness = saturate(s.fuzzRoughness);
    c.meanFreePath = s.meanFreePath;
    c.thickness = s.thickness;
    c.filmThickness = s.filmThickness;
    c.filmIor = s.filmIor;
    c.occlusion = saturate(s.occlusion);
    c.weight = saturate(weight);
    c.throughput = throughput;
    c.features = features;
    return c;
}

#endif // AGES_MAT_SURFACE_HLSL
