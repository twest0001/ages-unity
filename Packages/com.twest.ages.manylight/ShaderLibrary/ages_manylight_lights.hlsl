// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The light record (ages_manylight_gpu_light, 80 bytes). The shadow ray toward a
// light sample is in Shaders/EpicDerived. All positions are camera-relative.
#ifndef AGES_MANYLIGHT_LIGHTS_HLSL
#define AGES_MANYLIGHT_LIGHTS_HLSL

#define AGES_ML_TYPE_POINT 0u
#define AGES_ML_TYPE_SPOT  1u
#define AGES_ML_TYPE_RECT  2u
#define AGES_ML_LIGHT_TYPE_MASK   7u
#define AGES_ML_LIGHT_CAST_SHADOW (1u << 3)
#define AGES_ML_LIGHT_SOFT        (1u << 4)
#define AGES_ML_LIGHT_LAYER_SHIFT 16u

struct AgesMLLight
{
    float3 positionCr; float invRange;
    float3 color;      float sourceRadius;   // rect: half width
    float3 direction;  float sourceLength;   // rect: half height
    float3 tangent;    uint  flags;
    float  spotCosOuter; float spotScale;
    float  diffuseScale; float specularScale;
};

StructuredBuffer<AgesMLLight> _AgesMLLights;

uint AgesMLLightType(AgesMLLight light) { return light.flags & AGES_ML_LIGHT_TYPE_MASK; }

// AgesMLGetLightSampleRay (the shadow ray of a sample) is the ported sampling.
#include "ages_manylight_constants.hlsl"
#include "../Shaders/EpicDerived/Sampling/AgesMLLightRay.hlsl"

#endif
