// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Deterministic float transcendentals that ages::dmath lacks (DESIGN section 6.2).
// Computed in double with fixed polynomials (basic IEEE operations only), so every
// OS and compiler gives the same bits; tested against libm to <= 2 ulp.
#ifndef AGES_CLOTH_CMATH_HPP
#define AGES_CLOTH_CMATH_HPP

namespace ages {
namespace cloth {

float acosf_d(float x);          // x clamped to [-1, 1]
float asinf_d(float x);          // x clamped to [-1, 1]
float expf_d(float x);
float logf_d(float x);           // x <= 0 gives -infinity (0) or NaN
float powf_d(float x, float y);  // x >= 0; pow(0, y > 0) = 0, pow(x, 0) = 1

}  // namespace cloth
}  // namespace ages

#endif
