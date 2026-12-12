// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A host adapter with no engine behind it, so DXC can check the library alone.
#ifndef AGES_MAT_STUB_ADAPTER_HLSL
#define AGES_MAT_STUB_ADAPTER_HLSL

StructuredBuffer<float4> _AgesMatParams;
SamplerState ages_sampler_linear_repeat;
Texture2D _AgesMatTex0;
Texture2D _AgesMatTex1;

#define AGES_MAT_PARAM(index) _AgesMatParams[index]
#define AGES_MAT_SAMPLE(n, uv) _AgesMatTex##n.Sample(ages_sampler_linear_repeat, uv)
#define AGES_MAT_UNPACK_NORMAL(s) ((s).xyz * 2.0 - 1.0)
#define AGES_MAT_IRRADIANCE(normalWS) ((normalWS) * 0.5 + 0.5)
#define AGES_MAT_RADIANCE(dirWS, roughness, positionWS) ((dirWS) * (roughness) + (positionWS) * 0.0)

#endif
