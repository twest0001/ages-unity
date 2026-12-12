// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// For user shaders: the global distance field at a world position.
#ifndef AGES_SDF_SAMPLE_HLSL
#define AGES_SDF_SAMPLE_HLSL

#include "../Shaders/EpicDerived/ages_sdf_global.hlsl"

float3 AgesSdfSampleGlobalGradient(float3 positionWS)
{
    uint clipmap;
    if (!AgesSdfClipmapAt(positionWS, clipmap)) return 0.0f;
    const float h = AgesSdf_clipmap_misc[clipmap].x;
    float3 g;
    g.x = AgesSdfSampleGlobal(positionWS + float3(h, 0, 0)) - AgesSdfSampleGlobal(positionWS - float3(h, 0, 0));
    g.y = AgesSdfSampleGlobal(positionWS + float3(0, h, 0)) - AgesSdfSampleGlobal(positionWS - float3(0, h, 0));
    g.z = AgesSdfSampleGlobal(positionWS + float3(0, 0, h)) - AgesSdfSampleGlobal(positionWS - float3(0, 0, h));
    const float len = length(g);
    return len > 1e-6f ? g / len : 0.0f;
}

#endif
