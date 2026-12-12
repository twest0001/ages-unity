// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "src/amath.hpp"

#include <stdint.h>

#include "ages/core/dmath.hpp"

namespace ages {
namespace ag {
namespace amath {
namespace {

constexpr double kLn2 = 0.69314718055994530942;
constexpr double kLog2E = 1.44269504088896340736;
constexpr double kLog10Of2 = 0.30102999566398119521;

double from_bits(uint64_t b)
{
    double d;
    __builtin_memcpy(&d, &b, sizeof d);
    return d;
}
uint64_t to_bits(double d)
{
    uint64_t b;
    __builtin_memcpy(&b, &d, sizeof b);
    return b;
}
float inf_f() { return __builtin_inff(); }
float nan_f() { return __builtin_nanf(""); }

// Nearest integer (ties to even) for |x| < 2^51, without a library call.
double round_even(double x)
{
    const double k = 6755399441055744.0; // 1.5 * 2^52
    return (x + k) - k;
}

// 2^x for a double, |x| < 1000.
double exp2_d(double x)
{
    const double n = round_even(x);
    const double r = (x - n) * kLn2; // |r| <= 0.347
    // Taylor series of e^r; the first omitted term is below 1e-13.
    double p = 1.0 / 3628800.0;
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
    return p * from_bits((uint64_t)(1023 + (int64_t)n) << 52);
}

// log2 of a positive, finite, normal double.
double log2_d(double x)
{
    const uint64_t b = to_bits(x);
    int64_t e = (int64_t)(b >> 52) - 1023;
    double m = from_bits((b & 0x000FFFFFFFFFFFFFull) | 0x3FF0000000000000ull);
    if (m > 1.41421356237309504880) {
        m *= 0.5;
        ++e;
    }
    // ln m = 2 atanh(s), |s| <= 0.1716.
    const double s = (m - 1.0) / (m + 1.0);
    const double z = s * s;
    double p = 1.0 / 15.0;
    p = p * z + 1.0 / 13.0;
    p = p * z + 1.0 / 11.0;
    p = p * z + 1.0 / 9.0;
    p = p * z + 1.0 / 7.0;
    p = p * z + 1.0 / 5.0;
    p = p * z + 1.0 / 3.0;
    p = p * z + 1.0;
    return (double)e + (2.0 * s * p) * kLog2E;
}

// 2^x rounded to float, with overflow and underflow.
float exp2_to_float(double x)
{
    if (x >= 128.0) return inf_f();
    if (x < -151.0) return 0.0f;
    return (float)exp2_d(x);
}

// The argument checks log, log2 and log10 share. True if *out is the answer.
bool log_special(float x, float* out)
{
    if (x != x) *out = x;
    else if (x < 0.0f) *out = nan_f();
    else if (x == 0.0f) *out = -inf_f();
    else if (x == inf_f()) *out = x;
    else return false;
    return true;
}

} // namespace

float exp2(float x)
{
    if (x != x) return x;
    return exp2_to_float((double)x);
}

float exp(float x)
{
    if (x != x) return x;
    return exp2_to_float((double)x * kLog2E);
}

float log2(float x)
{
    float r;
    return log_special(x, &r) ? r : (float)log2_d((double)x);
}

float log(float x)
{
    float r;
    return log_special(x, &r) ? r : (float)(log2_d((double)x) * kLn2);
}

float log10(float x)
{
    float r;
    return log_special(x, &r) ? r : (float)(log2_d((double)x) * kLog10Of2);
}

float pow(float x, float y)
{
    if (y == 0.0f || x == 1.0f) return 1.0f;
    if (x != x || y != y) return nan_f();
    // The envelopes' default curve, once per sample. The long way gives x for every
    // x (checked over all floats), so skip it.
    if (y == 1.0f) return x;
    float sign = 1.0f;
    const bool y_inf = y == inf_f() || y == -inf_f();
    // Integer-ness of y: every float of magnitude >= 2^24 is an even integer.
    bool y_int = true, y_odd = false;
    if (!y_inf && y > -16777216.0f && y < 16777216.0f) {
        const int32_t i = (int32_t)y;
        y_int = (float)i == y;
        y_odd = y_int && (i & 1) != 0;
    }
    float ax = x;
    if (__builtin_signbit(x)) {
        ax = -x;
        if (x != 0.0f && ax != inf_f() && !y_int && !y_inf) return nan_f();
        if (y_odd) sign = -1.0f;
    }
    if (y_inf) {
        if (ax == 1.0f) return 1.0f;
        return (ax > 1.0f) == (y > 0.0f) ? inf_f() : 0.0f;
    }
    if (ax == 0.0f) return sign * (y > 0.0f ? 0.0f : inf_f());
    if (ax == inf_f()) return sign * (y > 0.0f ? inf_f() : 0.0f);
    const double t = (double)y * log2_d((double)ax);
    return sign * exp2_to_float(t);
}

float tan(float x)
{
    if (!(x - x == 0.0f)) return nan_f(); // NaN or infinity
    // x = n * pi/2 + r with pi/2 split in two (Cody-Waite).
    const double xd = (double)x;
    const double hi = 1.57079632673412561417, lo = 6.07710050650619224932e-11;
    double n = 0.0, r = xd;
    if (xd > 0.78 || xd < -0.78) {
        if (xd < 4503599627370496.0 && xd > -4503599627370496.0) {
            n = round_even(xd * 0.63661977236758134308);
            r = (xd - n * hi) - n * lo;
        } else {
            r = 0.0;
        }
    }
    const double z = r * r;
    double s = -1.0 / 1307674368000.0;
    s = s * z + 1.0 / 6227020800.0;
    s = s * z - 1.0 / 39916800.0;
    s = s * z + 1.0 / 362880.0;
    s = s * z - 1.0 / 5040.0;
    s = s * z + 1.0 / 120.0;
    s = s * z - 1.0 / 6.0;
    s = s * z * r + r;
    double c = 1.0 / 20922789888000.0;
    c = c * z - 1.0 / 87178291200.0;
    c = c * z + 1.0 / 479001600.0;
    c = c * z - 1.0 / 3628800.0;
    c = c * z + 1.0 / 40320.0;
    c = c * z - 1.0 / 720.0;
    c = c * z + 1.0 / 24.0;
    c = c * z - 0.5;
    c = c * z + 1.0;
    // An odd quadrant swaps sine and cosine.
    const bool odd = n > -9.2e18 && n < 9.2e18 && ((int64_t)n & 1) != 0;
    return (float)(odd ? -c / s : s / c);
}

float atan(float x)
{
    if (x != x || x == 0.0f) return x;
    double t = x < 0.0f ? -(double)x : (double)x;
    const bool inverted = t > 1.0;
    if (inverted) t = 1.0 / t;
    // atan t = pi/6 + atan((t sqrt3 - 1) / (t + sqrt3)) brings |t| under tan(pi/12).
    const bool shifted = t > 0.26794919243112270647;
    if (shifted) t = (t * 1.73205080756887729353 - 1.0) / (t + 1.73205080756887729353);
    const double z = t * t;
    double s = 0.0;
    for (int n = 12; n >= 0; --n) s = (n & 1 ? -1.0 : 1.0) / (double)(2 * n + 1) + z * s;
    double r = t * s;
    if (shifted) r += 0.52359877559829887308;
    if (inverted) r = 1.57079632679489661923 - r;
    return (float)(x < 0.0f ? -r : r);
}

float tanh(float x)
{
    if (x != x) return x;
    const double xd = (double)x;
    const double a = xd < 0.0 ? -xd : xd;
    if (a < 1.0 / 1024.0) {
        const double z = xd * xd;
        return (float)(xd - xd * z * (1.0 / 3.0 - z * (2.0 / 15.0)));
    }
    if (a > 20.0) return x > 0.0f ? 1.0f : -1.0f;
    const double e = exp2_d(2.0 * a * kLog2E);
    const double t = (e - 1.0) / (e + 1.0);
    return (float)(xd < 0.0 ? -t : t);
}

float sin(float x) { return dmath::sin(x); }
float cos(float x) { return dmath::cos(x); }

} // namespace amath
} // namespace ag
} // namespace ages
