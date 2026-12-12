// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Deterministic double-precision trig for the phys internals (ages/core dmath is
// float only). Our own code, not derived: plain Taylor series after range
// reduction, so Linux and Windows give the same bits. sqrt is the IEEE
// instruction. Build without fast-math and with -ffp-contract=off.
#ifndef AGES_PHYS_COMMON_DMATH64_HPP
#define AGES_PHYS_COMMON_DMATH64_HPP

namespace ages {
namespace phys {
namespace dm {

inline double sqrt(double x) { return __builtin_sqrt(x); }
inline float sqrt(float x) { return __builtin_sqrtf(x); }
inline double abs(double x) { return __builtin_fabs(x); }
inline float abs(float x) { return __builtin_fabsf(x); }

constexpr double kPi = 3.14159265358979323846;
constexpr double kHalfPi = 1.57079632679489661923;

// NaN for NaN, infinity or |radians| beyond 1e15.
inline void sincos(double radians, double* out_sin, double* out_cos)
{
    if (!(radians > -1e15 && radians < 1e15)) {
        *out_sin = *out_cos = __builtin_nan("");
        return;
    }
    const double scaled = radians * 0.63661977236758134308;  // 2 / pi
    const long long k = static_cast<long long>(scaled + (scaled >= 0 ? 0.5 : -0.5));
    // pi / 2 split so that k * hi is exact for the angles physics produces.
    const double hi = 1.5707963267341256e+00;
    const double lo = 6.0771005065061922e-11;
    const double r = (radians - double(k) * hi) - double(k) * lo;
    const double r2 = r * r;
    const double s = r * (1.0 + r2 * (-1.0 / 6.0 + r2 * (1.0 / 120.0 + r2 * (-1.0 / 5040.0 + r2 * (1.0 / 362880.0 +
                     r2 * (-1.0 / 39916800.0 + r2 * (1.0 / 6227020800.0 + r2 * (-1.0 / 1307674368000.0 +
                     r2 * (1.0 / 355687428096000.0)))))))));
    const double c = 1.0 + r2 * (-1.0 / 2.0 + r2 * (1.0 / 24.0 + r2 * (-1.0 / 720.0 + r2 * (1.0 / 40320.0 +
                     r2 * (-1.0 / 3628800.0 + r2 * (1.0 / 479001600.0 + r2 * (-1.0 / 87178291200.0 +
                     r2 * (1.0 / 20922789888000.0))))))));
    switch (static_cast<int>(k & 3)) {
    case 0: *out_sin = s; *out_cos = c; break;
    case 1: *out_sin = c; *out_cos = -s; break;
    case 2: *out_sin = -s; *out_cos = -c; break;
    default: *out_sin = -c; *out_cos = s; break;
    }
}
inline double sin(double x) { double s, c; sincos(x, &s, &c); return s; }
inline double cos(double x) { double s, c; sincos(x, &s, &c); return c; }

inline double atan(double x)
{
    if (x != x) return x;
    const bool negative = x < 0;
    double v = negative ? -x : x;
    const bool inverted = v > 1.0;
    if (inverted) v = 1.0 / v;
    // atan(v) = 2 atan(v / (1 + sqrt(1 + v^2))), applied three times: v < 0.1.
    for (int i = 0; i < 3; ++i) v = v / (1.0 + dm::sqrt(1.0 + v * v));
    const double v2 = v * v;
    double sum = 0;
    for (int n = 17; n >= 1; n -= 2) {
        const double term = 1.0 / double(n);
        sum = sum * v2 + (((n >> 1) & 1) ? -term : term);
    }
    double a = 8.0 * v * sum;
    if (inverted) a = kHalfPi - a;
    return negative ? -a : a;
}
// atan2(0, 0) is 0.
inline double atan2(double y, double x)
{
    if (x > 0) return dm::atan(y / x);
    if (x < 0) return y >= 0 ? dm::atan(y / x) + kPi : dm::atan(y / x) - kPi;
    if (y > 0) return kHalfPi;
    if (y < 0) return -kHalfPi;
    return 0;
}
inline double asin(double x)
{
    if (x >= 1) return kHalfPi;
    if (x <= -1) return -kHalfPi;
    return dm::atan2(x, dm::sqrt((1 - x) * (1 + x)));
}
inline double acos(double x)
{
    if (x >= 1) return 0;
    if (x <= -1) return kPi;
    return dm::atan2(dm::sqrt((1 - x) * (1 + x)), x);
}

}  // namespace dm
}  // namespace phys
}  // namespace ages

#endif
