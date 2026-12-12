// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "ages/animcore/math.hpp"

#include <string.h>

namespace ages {
namespace anim {
namespace {

constexpr float kLn2 = 0.69314718055994530942f;

float from_bits(uint32_t bits)
{
    float f;
    memcpy(&f, &bits, sizeof f);
    return f;
}
uint32_t to_bits(float f)
{
    uint32_t bits;
    memcpy(&bits, &f, sizeof bits);
    return bits;
}

}  // namespace

float det_exp(float x)
{
    if (x != x) return x;
    if (x > 88.72f) return __builtin_inff();
    if (x < -87.33f) return 0.0f;
    // x = k ln2 + r with |r| <= ln2 / 2; ln2 is split so the subtraction is exact enough.
    const float kf = __builtin_floorf(x * 1.44269504088896340736f + 0.5f);
    const float r = (x - kf * 0.693359375f) + kf * 2.12194440e-4f;
    const float p = 1.0f + r * (1.0f + r * (0.5f + r * (1.0f / 6.0f + r * (1.0f / 24.0f +
                    r * (1.0f / 120.0f + r * (1.0f / 720.0f + r * (1.0f / 5040.0f)))))));
    int k = int(kf);
    float out = p;
    if (k > 127) {
        out *= 2.0f;
        --k;
    }
    return out * from_bits(uint32_t(k + 127) << 23);
}

float det_log(float x)
{
    if (x != x) return x;
    if (x <= 0.0f) return -__builtin_inff();
    if (!finitef(x)) return x;
    int e = 0;
    if (x < 1.17549435e-38f) {
        x *= 8388608.0f;  // 2^23
        e = -23;
    }
    const uint32_t bits = to_bits(x);
    e += int(bits >> 23) - 127;
    float m = from_bits((bits & 0x007FFFFFu) | 0x3F800000u);  // [1, 2)
    if (m > 1.41421356f) {
        m *= 0.5f;
        ++e;
    }
    const float s = (m - 1.0f) / (m + 1.0f);
    const float s2 = s * s;
    const float series = 2.0f * s * (1.0f + s2 * (1.0f / 3.0f + s2 * (0.2f + s2 * (1.0f / 7.0f + s2 * (1.0f / 9.0f)))));
    return float(e) * kLn2 + series;
}

float det_pow(float x, float y)
{
    if (y == 0.0f) return 1.0f;
    if (x <= 0.0f) return 0.0f;
    return det_exp(y * det_log(x));
}

float det_asin(float x)
{
    x = clampf(x, -1.0f, 1.0f);
    return dmath::atan2(x, dmath::sqrt((1.0f - x) * (1.0f + x)));
}

float det_acos(float x)
{
    x = clampf(x, -1.0f, 1.0f);
    return dmath::atan2(dmath::sqrt((1.0f - x) * (1.0f + x)), x);
}

float wrap_angle(float radians)
{
    if (!finitef(radians)) return 0.0f;
    float a = radians - kTwoPi * __builtin_floorf((radians + kPi) / kTwoPi);
    if (a <= -kPi) a += kTwoPi;
    return a;
}

float ease(int32_t kind, float t)
{
    t = t > 0.0f ? (t < 1.0f ? t : 1.0f) : 0.0f;
    const float u = 1.0f - t;
    const bool low = t < 0.5f;
    const float m = low ? t : u;  // distance to the nearer end, for the in-out curves
    float half;
    switch (kind) {
    case AGES_EASE_CUBIC:
    case AGES_EASE_HERMITE_CUBIC: return t * t * (3.0f - 2.0f * t);
    case AGES_EASE_SINUSOIDAL: return 0.5f - 0.5f * dmath::cos(t * kPi);
    case AGES_EASE_QUAD_IN_OUT: half = 2.0f * m * m; break;
    case AGES_EASE_CUBIC_IN_OUT: half = 4.0f * m * m * m; break;
    case AGES_EASE_QUARTIC_IN_OUT: half = 8.0f * m * m * m * m; break;
    case AGES_EASE_QUINTIC_IN_OUT: half = 16.0f * m * m * m * m * m; break;
    case AGES_EASE_CIRC_IN: return 1.0f - dmath::sqrt(1.0f - t * t);
    case AGES_EASE_CIRC_OUT: return dmath::sqrt(1.0f - u * u);
    case AGES_EASE_CIRC_IN_OUT: half = 0.5f * (1.0f - dmath::sqrt(1.0f - 4.0f * m * m)); break;
    case AGES_EASE_EXP_IN: return t <= 0.0f ? 0.0f : det_exp((10.0f * t - 10.0f) * kLn2);
    case AGES_EASE_EXP_OUT: return t >= 1.0f ? 1.0f : 1.0f - det_exp(-10.0f * t * kLn2);
    case AGES_EASE_EXP_IN_OUT: half = m <= 0.0f ? 0.0f : 0.5f * det_exp((20.0f * m - 10.0f) * kLn2); break;
    default: return t;
    }
    return low ? half : 1.0f - half;
}

}  // namespace anim
}  // namespace ages
