// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Deterministic exp and pow: IEEE double operations only (series, then the
// exponent set by bits), rounded to float at the end.
#include "water_internal.hpp"

namespace ages {
namespace water {

namespace {

constexpr double kLn2 = 0.69314718055994530942;

double bits_to_double(uint64_t bits)
{
    double d;
    memcpy(&d, &bits, sizeof(d));
    return d;
}

// e^x for |x| small enough that 2^n stays normal.
double exp_core(double x)
{
    if (x != x) return x;
    if (x > 709.0) return __builtin_huge_val();
    if (x < -708.0) return 0.0;
    const double scaled = x / kLn2;
    const int64_t n = int64_t(scaled + (scaled >= 0 ? 0.5 : -0.5));
    const double r = x - double(n) * kLn2; // |r| <= ln2 / 2
    double term = 1.0, sum = 1.0;
    for (int i = 1; i <= 13; ++i) {
        term *= r / double(i);
        sum += term;
    }
    return sum * bits_to_double(uint64_t(n + 1023) << 52);
}

// ln x for finite x > 0 that is a normal double (every positive float is).
double log_core(double x)
{
    uint64_t bits;
    memcpy(&bits, &x, sizeof(bits));
    int64_t e = int64_t(bits >> 52) - 1023;
    double m = bits_to_double((bits & 0x000FFFFFFFFFFFFFull) | 0x3FF0000000000000ull); // [1, 2)
    if (m > 1.41421356237309504880) {
        m *= 0.5;
        ++e;
    }
    const double s = (m - 1.0) / (m + 1.0), s2 = s * s; // ln m = 2 atanh s
    double power = s, sum = s;
    for (int i = 3; i <= 21; i += 2) {
        power *= s2;
        sum += power / double(i);
    }
    return 2.0 * sum + double(e) * kLn2;
}

} // namespace

float exp_det(float x) { return float(exp_core(double(x))); }

float pow_det(float base, float exponent)
{
    if (exponent == 0.0f || base == 1.0f) return 1.0f;
    if (!(base > 0.0f)) return exponent > 0.0f ? 0.0f : __builtin_huge_valf();
    if (!finite(base)) return exponent > 0.0f ? base : 0.0f;
    return float(exp_core(double(exponent) * log_core(double(base))));
}

float log2_det(float x) { return float(log_core(double(x)) / kLn2); }

} // namespace water
} // namespace ages
