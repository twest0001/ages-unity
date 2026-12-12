// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Space: the host's axes and units (ages_space), as every direction, height,
// heading and centimetre constant in this library must see them. Nothing assumes
// an up axis, a handedness or a unit.
#ifndef AGES_ENVQ_SPACE_HPP
#define AGES_ENVQ_SPACE_HPP

#include "ages/ages_abi.h"
#include "ages/core/dmath.hpp"

namespace ages {
namespace envq {

struct Units {
    float meters_per_unit = 1.0f;
    // A length written in centimetres, in host units.
    float cm(float x) const { return x * 0.01f / meters_per_unit; }
};

struct Space {
    ages_vec3 up{};
    ages_vec3 forward{};
    ages_vec3 right{};
    Units units{};

    Space() = default;
    explicit Space(const ages_space& s)
        : up(dmath::normalize(s.up)), forward(dmath::normalize(s.forward)), right(dmath::normalize(s.right))
    {
        units.meters_per_unit = s.meters_per_unit;
    }

    // The part of v along up, signed.
    float vertical(ages_vec3 v) const { return dmath::dot(v, up); }
    // v without its part along up.
    ages_vec3 horizontal(ages_vec3 v) const { return dmath::sub(v, dmath::scale(up, vertical(v))); }

    // Rotation about up by `radians`, positive from forward toward right.
    ages_quat heading_rotation(float radians) const
    {
        // (forward x right) rotates forward toward right in either handedness.
        return dmath::quat_axis_angle(dmath::normalize(dmath::cross(forward, right)), radians);
    }
    // Heading of the horizontal part of `v`, in (-pi, pi]; 0 for a vertical vector.
    float heading_of(ages_vec3 v) const { return dmath::atan2(dmath::dot(v, right), dmath::dot(v, forward)); }
    ages_vec3 forward_of(ages_quat rot) const { return dmath::quat_rotate(rot, forward); }
    ages_vec3 right_of(ages_quat rot) const { return dmath::quat_rotate(rot, right); }
    float yaw_of(ages_quat rot) const { return heading_of(forward_of(rot)); }

    // The rotation that faces along `dir` with no roll: pitch, then heading.
    ages_quat rotation_to(ages_vec3 dir) const
    {
        const float x = dmath::dot(dir, forward);
        const float y = dmath::dot(dir, right);
        const float z = vertical(dir);
        const float yaw = dmath::atan2(y, x);
        const float pitch = dmath::atan2(z, dmath::sqrt(x * x + y * y));
        // (forward x up) tilts forward toward up in either handedness.
        const ages_quat tilt = dmath::quat_axis_angle(dmath::normalize(dmath::cross(forward, up)), pitch);
        return dmath::quat_mul(heading_rotation(yaw), tilt);
    }

    // A point at `f` along forward, `r` along right and `u` along up.
    ages_vec3 vec(float f, float r, float u) const
    {
        return dmath::add(dmath::add(dmath::scale(forward, f), dmath::scale(right, r)), dmath::scale(up, u));
    }
};

}  // namespace envq
}  // namespace ages

#endif
