// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// ages_mat_contract.hlsl - the seam between the host adapter (the URP template,
// track D) and the material library plus generated code (track B). Lead-owned.
// Engine-neutral: no engine include, macro or name may appear here.
//
// Include order in a shader:
//   1. the host adapter defines the AGES_MAT_* macros below;
//   2. the generated text of the topology (it includes ages_mat_surface.hlsl,
//      which includes this file, and defines AGES_MAT_CLOSURES / _TEXTURES
//      before doing so).
//
// Host macros:
//   AGES_MAT_PARAM(index)           float4 at _AgesMatParams[index] (uint index)
//   AGES_MAT_SAMPLE(n, uv)          float4 from material texture slot n (literal 0..15), implicit LOD
//   AGES_MAT_UNPACK_NORMAL(sample)  float3 tangent-space normal from a normal-map sample
//   AGES_MAT_IRRADIANCE(normalWS)   float3 ambient: the colour a white Lambert surface shows
//   AGES_MAT_RADIANCE(dirWS, roughness, positionWS)  float3 prefiltered environment
#ifndef AGES_MAT_CONTRACT_HLSL
#define AGES_MAT_CONTRACT_HLSL

#ifndef AGES_MAT_CLOSURES
#define AGES_MAT_CLOSURES 1
#endif

struct AgesMatInputs
{
    float3 positionWS;
    float3 normalWS;     // geometric, normalised, facing the viewer on back faces
    float4 tangentWS;    // w = bitangent sign
    float3 viewDirWS;    // surface to eye, normalised
    float2 uv0;
    float2 uv1;
    float4 vertexColor;
};

struct AgesMatClosure
{
    float3 normalWS;
    float3 tangentWS;
    float3 diffuseAlbedo;
    float3 f0;
    float3 f90;
    float  roughness;        // perceptual
    float  anisotropy;
    float  roughness2;
    float  roughness2Weight;
    float3 fuzzColor;
    float  fuzzAmount;
    float  fuzzRoughness;
    float3 meanFreePath;     // metres
    float  thickness;        // metres
    float  filmThickness;    // nanometres
    float  filmIor;
    float  occlusion;
    float  weight;           // coverage in the pixel
    float3 throughput;       // what the layers above let through
    uint   features;         // AGES_MAT_LAYER_*
};

struct AgesMatSurface
{
    AgesMatClosure closures[AGES_MAT_CLOSURES];
    uint   closureCount;
    float3 emissive;         // already weighted
    float3 normalWS;         // top closure's, for depth-normals and AO
    float  smoothness;       // top closure's, same use
    float  opacity;          // MASKED / TRANSLUCENT
    float  alphaCutoff;
};

// Generated per topology: reads the block at `base` and the textures.
void AgesMatBuildSurface(AgesMatInputs input, uint base, out AgesMatSurface surface);

// Provided by the library (ages_mat_lighting.hlsl).
// Units follow the host's convention: a white Lambert surface facing a light of
// colour C shows C. lightColor already includes distance and shadow attenuation.
float3 AgesMatEvaluateDirect(AgesMatSurface surface, AgesMatInputs input, float3 L, float3 lightColor);
// Ambient and reflections, without emissive.
float3 AgesMatEvaluateIndirect(AgesMatSurface surface, AgesMatInputs input);

#endif // AGES_MAT_CONTRACT_HLSL
