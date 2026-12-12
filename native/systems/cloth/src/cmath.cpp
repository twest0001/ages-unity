// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "cmath.hpp"

#include <stdint.h>
#include <string.h>

namespace ages {
namespace cloth {

namespace {

constexpr double kPiD = 3.14159265358979323846;
constexpr double kLn2 = 0.69314718055994530942;
constexpr double kSqrt2 = 1.41421356237309504880;

// ln(x) for finite x > 0 (normal or subnormal input of float origin).
double log_d(double x)
{
    uint64_t bits;
    memcpy(&bits, &x, sizeof bits);
    int e = int((bits >> 52) & 0x7FF) - 1023;
    bits = (bits & 0x000FFFFFFFFFFFFFull) | 0x3FF0000000000000ull;
    double m;
    memcpy(&m, &bits, sizeof m);
    if (m > kSqrt2) {
        m *= 0.5;
        ++e;
    }
    // ln(m) = 2 atanh((m - 1) / (m + 1)), |z| <= 0.1716
    const double z = (m - 1.0) / (m + 1.0);
    const double z2 = z * z;
    double p = 1.0 / 19.0;
    p = p * z2 + 1.0 / 17.0;
    p = p * z2 + 1.0 / 15.0;
    p = p * z2 + 1.0 / 13.0;
    p = p * z2 + 1.0 / 11.0;
    p = p * z2 + 1.0 / 9.0;
    p = p * z2 + 1.0 / 7.0;
    p = p * z2 + 1.0 / 5.0;
    p = p * z2 + 1.0 / 3.0;
    p = p * z2 + 1.0;
    return 2.0 * z * p + double(e) * kLn2;
}

double exp_d(double x)
{
    if (x > 90.0) return __builtin_huge_val();
    if (x < -105.0) return 0.0;
    const double q = x / kLn2;
    const int n = int(q + (q >= 0.0 ? 0.5 : -0.5));
    const double r = x - double(n) * kLn2;  // |r| <= 0.347
    double p = 1.0 / 479001600.0;
    p = p * r + 1.0 / 39916800.0;
    p = p * r + 1.0 / 3628800.0;
    p = p * r + 1.0 / 362880.0;
    p = p * r + 1.0 / 40320.0;
    p = p * r + 1.0 / 5040.0;
    p = p * r + 1.0 / 720.0;
    p = p * r + 1.0 / 120.0;
    p = p * r + 1.0 / 24.0;
    p = p * r + 1.0 / 6.0;
    p = p * r + 0.5;
    p = p * r + 1.0;
    p = p * r + 1.0;
    const uint64_t bits = uint64_t(n + 1023) << 52;
    double scale;
    memcpy(&scale, &bits, sizeof scale);
    return p * scale;
}

// asin(x) for |x| <= 0.5, Taylor series (converges as x^2 <= 0.25).
double asin_small(double x)
{
    const double x2 = x * x;
    double term = x;
    double sum = x;
    for (int k = 1; k <= 24; ++k) {
        term *= x2 * double(2 * k - 1) / double(2 * k);
        sum += term / double(2 * k + 1);
    }
    return sum;
}

double asin_d(double x)  // x in [-1, 1]
{
    const double a = x < 0 ? -x : x;
    double r;
    if (a <= 0.5)
        r = asin_small(a);
    else
        r = kPiD / 2 - 2.0 * asin_small(__builtin_sqrt((1.0 - a) * 0.5));
    return x < 0 ? -r : r;
}

}  // namespace

float asinf_d(float x)
{
    if (x != x) return x;
    const double c = x > 1.0f ? 1.0 : (x < -1.0f ? -1.0 : double(x));
    return float(asin_d(c));
}

float acosf_d(float x)
{
    if (x != x) return x;
    const double c = x > 1.0f ? 1.0 : (x < -1.0f ? -1.0 : double(x));
    if (c > 0.5) return float(2.0 * asin_small(__builtin_sqrt((1.0 - c) * 0.5)));
    return float(kPiD / 2 - asin_d(c));
}

float expf_d(float x)
{
    if (x != x) return x;
    return float(exp_d(double(x)));
}

float logf_d(float x)
{
    if (x != x) return x;
    if (x == 0.0f) return -__builtin_huge_valf();
    if (x < 0.0f) return __builtin_nanf("");
    if (x > 3.402823466e38f) return x;
    return float(log_d(double(x)));
}

float powf_d(float x, float y)
{
    if (y == 0.0f || x == 1.0f) return 1.0f;
    if (x != x || y != y) return x + y;
    if (x == 0.0f) return y > 0.0f ? 0.0f : __builtin_huge_valf();
    if (x < 0.0f) return __builtin_nanf("");  // no caller uses a negative base
    if (x > 3.402823466e38f) return y > 0.0f ? x : 0.0f;
    return float(exp_d(double(y) * log_d(double(x))));
}

}  // namespace cloth
}  // namespace ages
