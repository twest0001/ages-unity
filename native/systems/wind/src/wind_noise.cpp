// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "wind_noise.hpp"

#include "wind_math.hpp"

namespace ages {
namespace wind {
namespace {

float lattice(uint32_t x, uint32_t y, uint32_t channel, uint32_t seed)
{
    uint32_t h = seed ^ (x * 0x8da6b343u) ^ (y * 0xd8163841u) ^ (channel * 0xcb1ab31fu);
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    h *= 0x297a2d39u;
    h ^= h >> 15;
    return static_cast<float>(h >> 8) * (2.0f / 16777216.0f) - 1.0f;
}

// Value noise with `cells` lattice cells per tile. cells is a power of two.
float octave(float u, float v, uint32_t cells, uint32_t channel, uint32_t seed)
{
    const float x = frac(u) * static_cast<float>(cells);
    const float y = frac(v) * static_cast<float>(cells);
    const float fx = ffloor(x);
    const float fy = ffloor(y);
    const float tx = x - fx;
    const float ty = y - fy;
    const float sx = tx * tx * (3.0f - 2.0f * tx);
    const float sy = ty * ty * (3.0f - 2.0f * ty);
    const uint32_t mask = cells - 1u;
    const uint32_t x0 = static_cast<uint32_t>(fx) & mask;
    const uint32_t y0 = static_cast<uint32_t>(fy) & mask;
    const uint32_t x1 = (x0 + 1u) & mask;
    const uint32_t y1 = (y0 + 1u) & mask;
    const float a = flerp(lattice(x0, y0, channel, seed), lattice(x1, y0, channel, seed), sx);
    const float b = flerp(lattice(x0, y1, channel, seed), lattice(x1, y1, channel, seed), sx);
    return flerp(a, b, sy);
}

}  // namespace

void noise2(float u, float v, uint32_t seed, float* out_a, float* out_b)
{
    if (!(fabsf_(u) < 1e9f) || !(fabsf_(v) < 1e9f)) {  // also rejects NaN
        *out_a = 0.0f;
        *out_b = 0.0f;
        return;
    }
    *out_a = (octave(u, v, 8u, 0u, seed) + 0.5f * octave(u, v, 16u, 2u, seed)) * (1.0f / 1.5f);
    *out_b = (octave(u, v, 8u, 1u, seed) + 0.5f * octave(u, v, 16u, 3u, seed)) * (1.0f / 1.5f);
}

}  // namespace wind
}  // namespace ages
