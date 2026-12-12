// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// ages::ag::amath: deterministic maths for audio (DESIGN section 6.7). glibc and the
// MinGW CRT differ in the last bits of these functions, so ops call these and never
// std::, <cmath> transcendentals or compiler builtins for them. Each function computes
// in double (IEEE operations only, no fused multiply-add) and rounds once to float.
//
// Accuracy: <= 1 ulp for every finite float argument of exp, exp2, log, log2, log10,
// tanh; pow: <= 1 ulp while |y * log2(x)| <= 128 (the whole float result range);
// tan: <= 1 ulp for |x| <= 2^20 radians (deterministic, but less accurate, beyond);
// atan: <= 1 ulp everywhere.
// sin and cos forward to ages::dmath (a float series, see ages/core/dmath.hpp).
// sqrtf, fabsf and floorf from <math.h> are exact and may be used directly.
#ifndef AGES_AG_AMATH_HPP
#define AGES_AG_AMATH_HPP

namespace ages {
namespace ag {
namespace amath {

constexpr float kPi = 3.14159265358979323846f;

float exp(float x);
float exp2(float x);
float log(float x);    // NaN for x < 0, -inf for 0
float log2(float x);
float log10(float x);
float pow(float x, float y); // IEEE special cases as in C
float tan(float x);
float atan(float x); // +-pi/2 at the infinities
float tanh(float x);
float sin(float x);
float cos(float x);

} // namespace amath
} // namespace ag
} // namespace ages

#endif
