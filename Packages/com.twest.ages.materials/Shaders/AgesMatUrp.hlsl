// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The URP side of the host adapter (ages_mat_contract.hlsl): macros, the
// per-material constants. Included before the generated text of a topology.
#ifndef AGES_MAT_URP_HLSL
#define AGES_MAT_URP_HLSL

// URP's shadow lookups read this to keep transparent surfaces off the
// screen-space shadow texture, which only holds opaque depth.
#if defined(AGES_MAT_TRANSLUCENT)
    #define _SURFACE_TYPE_TRANSPARENT 1
#endif

#include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
#include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Lighting.hlsl"
#include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Shadows.hlsl"

StructuredBuffer<float4> _AgesMatParams;
CBUFFER_START(UnityPerMaterial)
    float _AgesMatParamBase;
CBUFFER_END

// Shared by every material texture (the name selects Unity's inline sampler).
SamplerState ages_sampler_linear_repeat;

#define AGES_MAT_PARAM(index) _AgesMatParams[index]
#define AGES_MAT_SAMPLE(n, uv) SAMPLE_TEXTURE2D(_AgesMatTex##n, ages_sampler_linear_repeat, uv)
#define AGES_MAT_UNPACK_NORMAL(s) UnpackNormal(s)
#define AGES_MAT_IRRADIANCE(normalWS) SampleSH(normalWS)
// The scene's reflection probe or sky only: no probe blending in these passes.
#define AGES_MAT_RADIANCE(dirWS, roughness, positionWS) GlossyEnvironmentReflection(dirWS, roughness, 1.0h, true)

#endif
