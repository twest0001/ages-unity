// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "ages/animcore/space.hpp"

namespace ages {
namespace anim {
namespace {

bool unit(ages_vec3 v) { return absf(dmath::length(v) - 1.0f) < 1e-3f; }

// Rotation matrix (column vectors) to quaternion.
ages_quat quat_from_matrix(const float m[3][3])
{
    ages_quat q;
    const float trace = m[0][0] + m[1][1] + m[2][2];
    if (trace > 0.0f) {
        const float s = dmath::sqrt(trace + 1.0f) * 2.0f;
        q = ages_quat{(m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, 0.25f * s};
    } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        const float s = dmath::sqrt(1.0f + m[0][0] - m[1][1] - m[2][2]) * 2.0f;
        q = ages_quat{0.25f * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[2][1] - m[1][2]) / s};
    } else if (m[1][1] > m[2][2]) {
        const float s = dmath::sqrt(1.0f + m[1][1] - m[0][0] - m[2][2]) * 2.0f;
        q = ages_quat{(m[0][1] + m[1][0]) / s, 0.25f * s, (m[1][2] + m[2][1]) / s, (m[0][2] - m[2][0]) / s};
    } else {
        const float s = dmath::sqrt(1.0f + m[2][2] - m[0][0] - m[1][1]) * 2.0f;
        q = ages_quat{(m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, 0.25f * s, (m[1][0] - m[0][1]) / s};
    }
    return quat_normalize(q);
}

}  // namespace

Space::Space(const ages_space& s)
{
    const float hand = s.handedness == AGES_HANDED_LEFT ? 1.0f : -1.0f;
    const ages_vec3 expected = dmath::cross(s.up, s.forward) * hand;
    valid_ = (s.handedness == AGES_HANDED_LEFT || s.handedness == AGES_HANDED_RIGHT) &&
             s.meters_per_unit > 0.0f && finitef(s.meters_per_unit) &&
             unit(s.up) && unit(s.forward) && unit(s.right) &&
             absf(dmath::dot(s.up, s.forward)) < 1e-3f &&
             dmath::distance(expected, s.right) < 1e-2f;
    if (!valid_) return;
    up_ = s.up;
    forward_ = s.forward;
    right_ = s.right;
    meters_per_unit_ = s.meters_per_unit;
    hand_ = hand;
}

ages_vec3 Space::axis(int32_t ages_axis) const
{
    return ages_axis == AGES_AXIS_RIGHT ? right_ : (ages_axis == AGES_AXIS_UP ? up_ : forward_);
}

ages_quat Space::yaw_about_up(ages_quat q) const
{
    ages_quat twist;
    quat_swing_twist(q, up_, nullptr, &twist);
    return twist;
}

float Space::heading(ages_vec3 v) const
{
    return dmath::atan2(dmath::dot(v, right_), dmath::dot(v, forward_));
}

ages_quat Space::heading_rotation(float radians) const
{
    return dmath::quat_axis_angle(up_, radians * hand_);
}

ages_quat Space::make_frame(ages_vec3 fwd, ages_vec3 up_hint) const
{
    const ages_vec3 f = dmath::normalize(fwd, forward_);
    const ages_vec3 side = up_hint - f * dmath::dot(up_hint, f);
    if (dmath::length_sq(side) < 1e-10f) return quat_from_to(forward_, f);
    const ages_vec3 u = dmath::normalize(side);
    const ages_vec3 r = dmath::cross(u, f) * hand_;
    const float to[3][3] = {{r.x, u.x, f.x}, {r.y, u.y, f.y}, {r.z, u.z, f.z}};
    const float from[3][3] = {{right_.x, right_.y, right_.z}, {up_.x, up_.y, up_.z},
                              {forward_.x, forward_.y, forward_.z}};
    float m[3][3];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) m[i][j] = to[i][0] * from[0][j] + to[i][1] * from[1][j] + to[i][2] * from[2][j];
    return quat_from_matrix(m);
}

}  // namespace anim
}  // namespace ages
