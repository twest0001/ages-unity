// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// sin, cos and pow in double precision that give the same bits on every
// compiler and platform (libm does not promise that).
#ifndef AGES_PCG_MATH_TRIG_HPP
#define AGES_PCG_MATH_TRIG_HPP

#include <stdint.h>
#include <string.h>

namespace ages {
namespace pcg {
namespace trig {

// Taylor series on |r| <= pi/4.
inline double sin_kernel(double r)
{
    const double z = r * r;
    double p = 1.0 / 355687428096000.0;  // 1/17!
    p = p * z - 1.0 / 1307674368000.0;
    p = p * z + 1.0 / 6227020800.0;
    p = p * z - 1.0 / 39916800.0;
    p = p * z + 1.0 / 362880.0;
    p = p * z - 1.0 / 5040.0;
    p = p * z + 1.0 / 120.0;
    p = p * z - 1.0 / 6.0;
    return r + r * z * p;
}
inline double cos_kernel(double r)
{
    const double z = r * r;
    double p = 1.0 / 20922789888000.0;  // 1/16!
    p = p * z - 1.0 / 87178291200.0;
    p = p * z + 1.0 / 479001600.0;
    p = p * z - 1.0 / 3628800.0;
    p = p * z + 1.0 / 40320.0;
    p = p * z - 1.0 / 720.0;
    p = p * z + 1.0 / 24.0;
    p = p * z - 0.5;
    return 1.0 + z * p;
}

// sin(x + shift * pi/2).
inline double sin_quadrant(double x, int64_t shift)
{
    if (!(x > -1.0e15 && x < 1.0e15)) return 0.0;
    const double k = __builtin_floor(x * 0.63661977236758134308 + 0.5);
    const double r = (x - k * 1.57079632673412561417e+00) - k * 6.07710050650619224932e-11;
    switch ((static_cast<int64_t>(k) + shift) & 3) {
    case 0: return sin_kernel(r);
    case 1: return cos_kernel(r);
    case 2: return -sin_kernel(r);
    default: return -cos_kernel(r);
    }
}
inline double sin(double x) { return sin_quadrant(x, 0); }
inline double cos(double x) { return sin_quadrant(x, 1); }

// Natural log of a positive, normal number.
inline double log(double x)
{
    uint64_t bits;
    memcpy(&bits, &x, sizeof bits);
    int64_t e = static_cast<int64_t>((bits >> 52) & 0x7FF) - 1023;
    bits = (bits & 0x000FFFFFFFFFFFFFull) | 0x3FF0000000000000ull;
    double m;
    memcpy(&m, &bits, sizeof m);
    if (m > 1.41421356237309504880) {
        m *= 0.5;
        ++e;
    }
    const double s = (m - 1.0) / (m + 1.0), z = s * s;
    double p = 1.0 / 23.0;
    for (int n = 21; n >= 3; n -= 2) p = p * z + 1.0 / n;
    return static_cast<double>(e) * 0.69314718055994530942 + 2.0 * (s + s * z * p);
}

inline double exp(double x)
{
    if (x != x) return x;
    if (x > 709.0) return __builtin_inf();
    if (x < -708.0) return 0.0;
    const double k = __builtin_floor(x * 1.44269504088896340736 + 0.5);
    const double r = (x - k * 6.93147180369123816490e-01) - k * 1.90821492927058770002e-10;
    double p = 1.0 / 6227020800.0;  // 1/13!
    double f = 479001600.0;
    for (int n = 12; n >= 1; --n) {
        p = p * r + 1.0 / f;
        f /= n;
    }
    p = p * r + 1.0;
    const uint64_t bits = static_cast<uint64_t>(static_cast<int64_t>(k) + 1023) << 52;
    double scale;
    memcpy(&scale, &bits, sizeof scale);
    return p * scale;
}

// x^y for x >= 0.
inline double pow(double x, double y)
{
    if (y == 0.0 || x == 1.0) return 1.0;
    if (y == 1.0) return x;
    if (!(x > 2.2250738585072014e-308)) return y > 0 ? 0.0 : __builtin_inf();
    return exp(y * log(x));
}

}  // namespace trig
}  // namespace pcg
}  // namespace ages

#endif
