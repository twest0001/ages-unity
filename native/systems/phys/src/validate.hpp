// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Input checks of the ABI boundary (docs/systems/phys/DESIGN.md section 5.2).
#ifndef AGES_PHYS_SRC_VALIDATE_HPP
#define AGES_PHYS_SRC_VALIDATE_HPP

#include "units.hpp"

namespace ages {
namespace phys {

// NaN and infinities fail; so do magnitudes that would overflow squared lengths.
inline bool finite_f(float v) { return v >= -1.0e18f && v <= 1.0e18f; }
inline bool finite_v(const ages_vec3& v) { return finite_f(v.x) && finite_f(v.y) && finite_f(v.z); }

// Unit within 1e-3 (then renormalised by Units::rot_in).
inline bool unit_q(const ages_quat& q)
{
    if (!finite_f(q.x) || !finite_f(q.y) || !finite_f(q.z) || !finite_f(q.w)) return false;
    const float n = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    return n > 0.998f && n < 1.002f;
}

}  // namespace phys
}  // namespace ages

#endif  // AGES_PHYS_SRC_VALIDATE_HPP
