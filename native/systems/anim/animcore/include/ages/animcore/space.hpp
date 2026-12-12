// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ages::anim::Space: the host's axes and units (ages_space). Every use of "up",
// "forward", "right", height, ground plane, heading or a length constant goes
// through it (docs/systems/animation/DESIGN.md section 8).
#ifndef AGES_ANIMCORE_SPACE_HPP
#define AGES_ANIMCORE_SPACE_HPP

#include "ages/animcore/transform.hpp"

namespace ages {
namespace anim {

struct Space {
    Space() = default;  // right-handed, Z up, -Y right, X forward, metres
    explicit Space(const ages_space& s);

    // False if the ages_space was not an orthonormal basis with a matching
    // handedness and positive meters_per_unit (the defaults are then kept).
    bool valid() const { return valid_; }

    ages_vec3 up() const { return up_; }
    ages_vec3 forward() const { return forward_; }
    ages_vec3 right() const { return right_; }
    ages_vec3 axis(int32_t ages_axis) const;  // AGES_AXIS_RIGHT / UP / FORWARD
    float meters_per_unit() const { return meters_per_unit_; }

    float vertical(ages_vec3 v) const { return dmath::dot(v, up_); }
    ages_vec3 horizontal(ages_vec3 v) const { return v - up_ * vertical(v); }
    float component(ages_vec3 v, int32_t ages_axis) const { return dmath::dot(v, axis(ages_axis)); }
    ages_vec3 from_components(float right, float up, float forward) const
    {
        return right_ * right + up_ * up + forward_ * forward;
    }

    // The part of q that rotates about up (swing-twist twist).
    ages_quat yaw_about_up(ages_quat q) const;
    // Heading of the horizontal part of v: 0 = forward, positive toward right, radians.
    float heading(ages_vec3 v) const;
    // Rotation about up that turns forward toward right by `radians`.
    ages_quat heading_rotation(float radians) const;
    // Rotation taking (forward(), up()) to (fwd, up_hint). `fwd` is kept exactly;
    // up_hint is made orthogonal to it. Degenerate input falls back to the shortest
    // rotation of forward() onto fwd.
    ages_quat make_frame(ages_vec3 fwd, ages_vec3 up_hint) const;

    // A length given in centimetres, in host units.
    float cm(float centimetres) const { return centimetres * (0.01f / meters_per_unit_); }
    static float deg(float degrees) { return deg_to_rad(degrees); }

private:
    ages_vec3 up_ = {0.0f, 0.0f, 1.0f};
    ages_vec3 forward_ = {1.0f, 0.0f, 0.0f};
    ages_vec3 right_ = {0.0f, -1.0f, 0.0f};
    float meters_per_unit_ = 1.0f;
    float hand_ = -1.0f;  // right = hand_ * cross(up, forward)
    bool valid_ = true;
};

}  // namespace anim
}  // namespace ages

#endif
