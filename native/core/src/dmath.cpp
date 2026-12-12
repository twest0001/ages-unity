// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Computed in double with Taylor series, so results do not depend on a C library.
#include "ages/core/dmath.hpp"

#include <stdint.h>

namespace ages {
namespace dmath {
namespace {

constexpr double kPiD = 3.14159265358979323846;
// pi/2 split so that x - k*pi/2 keeps its precision.
constexpr double kHalfPiHi = 1.57079632679489655800e+00;
constexpr double kHalfPiLo = 6.12323399573676603587e-17;

// |r| <= pi/4: both series are accurate to about 1e-15 there.
double sin_series(double r)
{
    const double r2 = r * r;
    double p = 1.0 / 6227020800.0;      // r^13 / 13!
    p = p * r2 - 1.0 / 39916800.0;
    p = p * r2 + 1.0 / 362880.0;
    p = p * r2 - 1.0 / 5040.0;
    p = p * r2 + 1.0 / 120.0;
    p = p * r2 - 1.0 / 6.0;
    return r + r * r2 * p;
}
double cos_series(double r)
{
    const double r2 = r * r;
    double p = 1.0 / 87178291200.0;     // r^14 / 14!
    p = p * r2 - 1.0 / 479001600.0;
    p = p * r2 + 1.0 / 3628800.0;
    p = p * r2 - 1.0 / 40320.0;
    p = p * r2 + 1.0 / 720.0;
    p = p * r2 - 1.0 / 24.0;
    p = p * r2 + 0.5;
    return 1.0 - r2 * p;
}

// atan for 0 <= z <= 1.
double atan_unit(double z)
{
    double base = 0.0;
    if (z > 0.41421356237309503) {  // tan(pi/8)
        base = kPiD / 4.0;
        z = (z - 1.0) / (z + 1.0);
    }
    const double z2 = z * z;
    double p = 0.0;
    for (int n = 14; n >= 1; --n) p = p * z2 + ((n & 1) ? -1.0 : 1.0) / double(2 * n + 1);
    return base + z + z * z2 * p;
}

}  // namespace

void sincos(float radians, float* out_sin, float* out_cos)
{
    double x = radians;
    if (!(x - x == 0.0)) {  // NaN or infinity
        *out_sin = *out_cos = __builtin_nanf("");
        return;
    }
    if (__builtin_fabs(x) > 1e9) {  // far past float precision; keep the cast in range
        const double turns = x / (2.0 * kPiD);
        x = __builtin_fabs(turns) < 1e18 ? (turns - double(int64_t(turns))) * (2.0 * kPiD) : 0.0;
    }
    const double q = x / kHalfPiHi;
    const int64_t k = int64_t(q + (q >= 0.0 ? 0.5 : -0.5));
    const double r = (x - double(k) * kHalfPiHi) - double(k) * kHalfPiLo;
    const double s = sin_series(r), c = cos_series(r);
    switch (k & 3) {
    case 0: *out_sin = float(s); *out_cos = float(c); break;
    case 1: *out_sin = float(c); *out_cos = float(-s); break;
    case 2: *out_sin = float(-s); *out_cos = float(-c); break;
    default: *out_sin = float(-c); *out_cos = float(s); break;
    }
}

float sin(float radians)
{
    float s, c;
    sincos(radians, &s, &c);
    return s;
}

float cos(float radians)
{
    float s, c;
    sincos(radians, &s, &c);
    return c;
}

float atan2(float y, float x)
{
    if (y != y || x != x) return __builtin_nanf("");
    const double ax = __builtin_fabs(double(x)), ay = __builtin_fabs(double(y));
    if (ax == 0.0 && ay == 0.0) return 0.0f;
    double a;
    if (ax == ay) a = kPiD / 4.0;  // also covers both infinite
    else if (ax > ay) a = atan_unit(ay / ax);
    else a = kPiD / 2.0 - atan_unit(ax / ay);
    if (x < 0.0f) a = kPiD - a;
    return float(y < 0.0f ? -a : a);
}

}  // namespace dmath
}  // namespace ages
