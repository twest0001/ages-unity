// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The functions ages::dmath lacks (exp, log2, pow, tanh), written without the C
// maths library so results match across platforms. Accurate to float rounding
// over the ranges the wind simulation uses. Build with -ffp-contract=off.
#ifndef AGES_WIND_MATH_HPP
#define AGES_WIND_MATH_HPP

#include <stdint.h>

#include "ages/core/dmath.hpp"

namespace ages {
namespace wind {

inline float fmin2(float a, float b) { return a < b ? a : b; }
inline float fmax2(float a, float b) { return a > b ? a : b; }
inline float fclamp(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
inline float saturate(float x) { return fclamp(x, 0.0f, 1.0f); }
inline float flerp(float a, float b, float t) { return a + (b - a) * t; }
inline float ffloor(float x) { return __builtin_floorf(x); }
inline float fabsf_(float x) { return __builtin_fabsf(x); }
inline float frac(float x) { return x - ffloor(x); }
inline float smoothstep(float a, float b, float x)
{
    const float t = saturate((x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}

// 2^x. x is clamped to the exponent range of a normal float; NaN stays NaN.
inline float exp2_(float x)
{
    if (x != x) return x;
    x = fclamp(x, -126.0f, 127.0f);
    const float n = ffloor(x + 0.5f);
    const float y = (x - n) * 0.693147180559945f;  // |y| <= ln(2) / 2
    const float p = 1.0f + y * (1.0f + y * (0.5f + y * (1.66666666666667e-1f + y * (4.16666666666667e-2f +
                    y * (8.33333333333333e-3f + y * (1.38888888888889e-3f + y * 1.98412698412698e-4f))))));
    const uint32_t bits = static_cast<uint32_t>(static_cast<int32_t>(n) + 127) << 23;
    float two_n;
    __builtin_memcpy(&two_n, &bits, sizeof(two_n));
    return p * two_n;
}

inline float exp_(float x) { return exp2_(x * 1.44269504088896f); }

// log2(x). Values at or below the smallest normal float give -126.
inline float log2_(float x)
{
    if (x != x) return x;
    if (!(x > 1.17549435e-38f)) return -126.0f;
    uint32_t bits;
    __builtin_memcpy(&bits, &x, sizeof(bits));
    int32_t e = static_cast<int32_t>(bits >> 23) - 127;
    bits = (bits & 0x007fffffu) | 0x3f800000u;
    float m;
    __builtin_memcpy(&m, &bits, sizeof(m));  // [1, 2)
    if (m > 1.41421356237f) {
        m *= 0.5f;
        e += 1;
    }
    const float t = (m - 1.0f) / (m + 1.0f);
    const float t2 = t * t;
    const float ln_m = 2.0f * t * (1.0f + t2 * (0.333333333333f + t2 * (0.2f + t2 * (0.142857142857f +
                       t2 * 0.111111111111f))));
    return static_cast<float>(e) + ln_m * 1.44269504088896f;
}

// x^y for x >= 0; a non-positive base gives 1 when y is 0 and 0 otherwise.
inline float pow_(float x, float y)
{
    if (y == 0.0f) return 1.0f;
    if (!(x > 0.0f)) return 0.0f;
    return exp2_(y * log2_(x));
}

inline float tanh_(float x)
{
    if (x > 9.0f) return 1.0f;
    if (x < -9.0f) return -1.0f;
    if (x < 0.1f && x > -0.1f) {
        const float x2 = x * x;
        return x * (1.0f - x2 * (0.333333333333f - x2 * 0.133333333333f));
    }
    const float e = exp_(2.0f * x);
    return (e - 1.0f) / (e + 1.0f);
}

}  // namespace wind
}  // namespace ages

#endif
