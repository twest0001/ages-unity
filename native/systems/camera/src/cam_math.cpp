// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "cam_math.h"

#include <stdint.h>

namespace ages {
namespace camera {

namespace {

constexpr float kLn2 = 0.69314718055994530942f;

// 2^i for an integer i in [-126, 127], built from the exponent bits.
float pow2i(int32_t i)
{
    union { uint32_t u; float f; } v;
    v.u = static_cast<uint32_t>(i + 127) << 23;
    return v.f;
}

}  // namespace

float dpow2(float x)
{
    if (!(x == x)) return x;
    if (x > 127.0f) x = 127.0f;
    if (x < -126.0f) return 0.0f;
    int32_t i = static_cast<int32_t>(x);
    if (static_cast<float>(i) > x) --i;  // floor
    const float r = (x - static_cast<float>(i)) * kLn2;  // [0, ln 2)
    // Taylor series of e^r; the error at ln 2 is below float precision after r^8.
    const float p = 1.0f + r * (1.0f + r * (1.0f / 2.0f + r * (1.0f / 6.0f + r * (1.0f / 24.0f +
                    r * (1.0f / 120.0f + r * (1.0f / 720.0f + r * (1.0f / 5040.0f + r * (1.0f / 40320.0f))))))));
    return p * pow2i(i);
}

float dexp(float x) { return dpow2(x * 1.44269504088896340736f); }

float dlog(float x)
{
    if (!(x > 0.0f)) return -1.0e30f;
    union { float f; uint32_t u; } v;
    v.f = x;
    int32_t e = static_cast<int32_t>((v.u >> 23) & 0xFFu) - 127;
    v.u = (v.u & 0x007FFFFFu) | 0x3F800000u;  // mantissa in [1, 2)
    // ln m = 2 atanh((m - 1) / (m + 1))
    const float z = (v.f - 1.0f) / (v.f + 1.0f);
    const float z2 = z * z;
    const float s = z * (1.0f + z2 * (1.0f / 3.0f + z2 * (1.0f / 5.0f + z2 * (1.0f / 7.0f +
                    z2 * (1.0f / 9.0f + z2 * (1.0f / 11.0f + z2 * (1.0f / 13.0f)))))));
    return 2.0f * s + static_cast<float>(e) * kLn2;
}

float datan(float x) { return dmath::atan2(x, 1.0f); }

float dasin(float x)
{
    x = clampf(x, -1.0f, 1.0f);
    return dmath::atan2(x, dmath::sqrt((1.0f - x) * (1.0f + x)));
}

float dacos(float x)
{
    x = clampf(x, -1.0f, 1.0f);
    return dmath::atan2(dmath::sqrt((1.0f - x) * (1.0f + x)), x);
}

float wrap_pi(float radians)
{
    if (!(radians == radians)) return 0.0f;
    if (absf(radians) > 1.0e6f) return 0.0f;
    const float turns = radians / dmath::kTwoPi;
    int32_t n = static_cast<int32_t>(turns);
    float r = radians - static_cast<float>(n) * dmath::kTwoPi;
    if (r > dmath::kPi) r -= dmath::kTwoPi;
    if (r <= -dmath::kPi) r += dmath::kTwoPi;
    return r;
}

}  // namespace camera
}  // namespace ages
