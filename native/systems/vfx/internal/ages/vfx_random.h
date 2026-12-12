/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * vfx_random.h - the particle hash, shared by the CPU kernel, its tests and (as a
 * hand-written twin) the HLSL. PCG4D, from Jarzynski and Olano, "Hash Functions
 * for GPU Rendering", JCGT 2020. Lead-owned. */
#ifndef AGES_VFX_RANDOM_H
#define AGES_VFX_RANDOM_H

#include <stdint.h>

static inline void ages_vfx_pcg4d(uint32_t v[4])
{
    for (int i = 0; i < 4; ++i) v[i] = v[i] * 1664525u + 1013904223u;
    v[0] += v[1] * v[3]; v[1] += v[2] * v[0]; v[2] += v[0] * v[1]; v[3] += v[1] * v[2];
    for (int i = 0; i < 4; ++i) v[i] ^= v[i] >> 16;
    v[0] += v[1] * v[3]; v[1] += v[2] * v[0]; v[2] += v[0] * v[1]; v[3] += v[1] * v[2];
}

/* A float in [0, 1) from the top 24 bits; HLSL must use the same expression. */
static inline float ages_vfx_unorm(uint32_t x)
{
    return (float)(x >> 8) * (1.0f / 16777216.0f);
}

#endif /* AGES_VFX_RANDOM_H */
