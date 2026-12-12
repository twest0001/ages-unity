// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Small maths of the "hair" system that ages_core's dmath.hpp does not have.
#ifndef AGES_HAIR_MATH_HPP
#define AGES_HAIR_MATH_HPP

#include "ages/core/dmath.hpp"

namespace ages {
namespace hair {

// Shortest rotation taking unit vector `from` to unit vector `to`.
inline ages_quat quat_between(ages_vec3 from, ages_vec3 to)
{
    using namespace ages::dmath;
    const float d = dot(from, to);
    if (d < -0.999999f) {
        // Opposite: any axis perpendicular to `from`.
        ages_vec3 axis = cross(from, v3(1.0f, 0.0f, 0.0f));
        if (length_sq(axis) < 1e-6f) axis = cross(from, v3(0.0f, 1.0f, 0.0f));
        axis = normalize(axis);
        return ages_quat{axis.x, axis.y, axis.z, 0.0f};
    }
    const ages_vec3 c = cross(from, to);
    return quat_normalize(ages_quat{c.x, c.y, c.z, 1.0f + d});
}

} // namespace hair
} // namespace ages

#endif // AGES_HAIR_MATH_HPP
