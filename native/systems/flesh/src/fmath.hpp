// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Deterministic float helpers the flesh solver needs and ages::dmath lacks:
// no libm calls, so Linux and Windows builds give the same bits.
#ifndef AGES_FLESH_FMATH_HPP
#define AGES_FLESH_FMATH_HPP

#include <stdint.h>

namespace ages {
namespace flesh {

inline float fsqrt(float x) { return __builtin_sqrtf(x); }
inline float fabsolute(float x) { return __builtin_fabsf(x); }

// Natural logarithm of a finite normal x > 0.
inline float ln_pos(float x)
{
    uint32_t bits;
    __builtin_memcpy(&bits, &x, sizeof(bits));
    int32_t exponent = int32_t((bits >> 23) & 0xFFu) - 127;
    bits = (bits & 0x007FFFFFu) | 0x3F800000u;
    float m;
    __builtin_memcpy(&m, &bits, sizeof(m));
    if (m > 1.41421356f) { m *= 0.5f; ++exponent; }
    const float t = (m - 1.0f) / (m + 1.0f);
    const float t2 = t * t;
    const float ln_m = 2.0f * t * (1.0f + t2 * (1.0f / 3.0f + t2 * (1.0f / 5.0f + t2 * (1.0f / 7.0f + t2 * (1.0f / 9.0f)))));
    return ln_m + float(exponent) * 0.69314718f;
}

// x^e for finite x > 0 and moderate e (the result must stay a normal float).
inline float pow_pos(float x, float e)
{
    if (x == 1.0f || e == 0.0f) return 1.0f;
    if (e == 1.0f) return x;
    if (e == 0.5f) return fsqrt(x);
    const float ln2 = 0.69314718f;
    float y = e * ln_pos(x);
    if (y > 80.0f) y = 80.0f;
    if (y < -80.0f) y = -80.0f;
    const int32_t k = int32_t(y / ln2 + (y >= 0.0f ? 0.5f : -0.5f));
    const float f = y - float(k) * ln2;
    const float exp_f = 1.0f + f * (1.0f + f * (0.5f + f * (1.0f / 6.0f + f * (1.0f / 24.0f +
                        f * (1.0f / 120.0f + f * (1.0f / 720.0f + f * (1.0f / 5040.0f)))))));
    const uint32_t scale_bits = uint32_t(k + 127) << 23;
    float scale;
    __builtin_memcpy(&scale, &scale_bits, sizeof(scale));
    return exp_f * scale;
}

} // namespace flesh
} // namespace ages

#endif
