// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the kernels: the entry point, colour helpers and our own hash.
#ifndef AGES_TG_COMMON_HLSL
#define AGES_TG_COMMON_HLSL

#include "ages_tg_bindings.hlsl"

// Each kernel defines this; CSMain writes it to every pixel of the dispatch rectangle.
float4 ages_tg_eval(uint2 pixel, float2 uv);

[numthreads(AGES_TG_THREADS, AGES_TG_THREADS, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID)
{
    if (!ages_tg_in_tile(dtid)) return;
    uint2 pixel = ages_tg_pixel(dtid);
    _TgOut[pixel] = ages_tg_eval(pixel, ages_tg_uv(pixel));
}

#define AGES_TG_TWO_PI 6.28318530718f

int ages_tg_param_int(uint slot) { return asint(_TgParam[slot].x); }

// Rec.709 weights on linear values.
float ages_tg_luma(float3 c) { return dot(c, float3(0.2126f, 0.7152f, 0.0722f)); }

float2 ages_tg_rotate(float2 p, float radians)
{
    float c = cos(radians), s = sin(radians);
    return float2(c * p.x - s * p.y, s * p.x + c * p.y);
}

// u of a 1024 x 1 lookup texture for a value in [0, 1].
float2 ages_tg_lut_uv(float v) { return float2(saturate(v) * (1023.0f / 1024.0f) + 0.5f / 1024.0f, 0.5f); }

// PCG-style integer hash.
uint ages_tg_hash(uint v)
{
    uint s = v * 747796405u + 2891336453u;
    uint w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u;
    return (w >> 22u) ^ w;
}

#endif
