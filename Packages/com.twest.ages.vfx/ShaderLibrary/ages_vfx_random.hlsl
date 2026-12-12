// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// HLSL twin of vfx_random.h: PCG4D (Jarzynski and Olano, JCGT 2020) and the
// float conversion. Must stay bit-for-bit the same as the C.
#ifndef AGES_VFX_RANDOM_HLSL
#define AGES_VFX_RANDOM_HLSL

uint4 AgesVfxPcg4d(uint4 v)
{
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.w;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v.w += v.y * v.z;
    v ^= v >> 16u;
    v.x += v.y * v.w;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v.w += v.y * v.z;
    return v;
}

// [0, 1) from the top 24 bits.
float4 AgesVfxUnorm(uint4 x)
{
    return float4(x >> 8u) * (1.0 / 16777216.0);
}

#endif
