// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Transforms and quaternion helpers.
//
// Transform multiplication: a * b applies a, then b (child to parent), so
//   model = local * parent_model.
// Quaternion multiplication (math.hpp): a * b applies b, then a.
// Scale is per axis, without shear. Negative scale is not mirrored specially.
#ifndef AGES_ANIMCORE_TRANSFORM_HPP
#define AGES_ANIMCORE_TRANSFORM_HPP

#include "ages/animcore/math.hpp"

namespace ages {
namespace anim {

/* ---- quaternions ----------------------------------------------------------- */
inline ages_quat quat_identity() { return dmath::quat_identity(); }
inline ages_quat quat_inverse(ages_quat q) { return dmath::quat_conjugate(q); }  // unit q
inline ages_quat quat_normalize(ages_quat q) { return dmath::quat_normalize(q); }
inline float quat_dot(ages_quat a, ages_quat b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
inline ages_quat quat_negate(ages_quat q) { return ages_quat{-q.x, -q.y, -q.z, -q.w}; }
// q or -q, whichever is in the same hemisphere as `reference`.
inline ages_quat quat_closest(ages_quat q, ages_quat reference)
{
    return quat_dot(q, reference) < 0.0f ? quat_negate(q) : q;
}
ages_quat quat_nlerp(ages_quat a, ages_quat b, float t);  // shortest path, normalized
ages_quat quat_slerp(ages_quat a, ages_quat b, float t);  // shortest path
// Shortest rotation taking unit vector `from` to unit vector `to`.
ages_quat quat_from_to(ages_vec3 from, ages_vec3 to);
// Axis (unit) and angle in [0, pi]; identity gives angle 0 and a zero axis.
void quat_to_axis_angle(ages_quat q, ages_vec3* out_axis, float* out_angle);
// Rotation vector = axis * angle, and back.
ages_vec3 quat_to_rotation_vector(ages_quat q);
ages_quat quat_from_rotation_vector(ages_vec3 v);
float quat_angle_between(ages_quat a, ages_quat b);  // radians, [0, pi]
// q = swing * twist (twist is applied first and rotates about `axis`, unit).
void quat_swing_twist(ages_quat q, ages_vec3 axis, ages_quat* out_swing, ages_quat* out_twist);

// The only Euler convention in the animation libraries, on a bone's own axes:
// pitch about Y, yaw about Z, roll about X (roll applied first, then pitch, then
// yaw). Yaw is right-handed about +Z; positive pitch and roll are left-handed
// about +Y and +X. Radians.
ages_quat euler_bone_local(float pitch_y, float yaw_z, float roll_x);
// Inverse of euler_bone_local; pitch is in [-pi/2, pi/2].
void quat_to_euler_bone_local(ages_quat q, float* pitch_y, float* yaw_z, float* roll_x);

/* ---- transforms ------------------------------------------------------------ */
inline float safe_recip(float x) { return absf(x) <= kSmall ? 0.0f : 1.0f / x; }
inline ages_vec3 safe_recip(ages_vec3 v) { return ages_vec3{safe_recip(v.x), safe_recip(v.y), safe_recip(v.z)}; }

struct Transform {
    ages_quat q = {0.0f, 0.0f, 0.0f, 1.0f};
    ages_vec3 t = {0.0f, 0.0f, 0.0f};
    ages_vec3 s = {1.0f, 1.0f, 1.0f};

    Transform() = default;
    Transform(ages_quat rotation, ages_vec3 translation, ages_vec3 scale = ages_vec3{1.0f, 1.0f, 1.0f})
        : q(rotation), t(translation), s(scale) {}

    static Transform identity() { return Transform(); }
    static Transform from(const ages_transform& a) { return Transform(a.rot, a.pos, a.scale); }
    ages_transform to_ages() const
    {
        ages_transform out = {};
        out.rot = q;
        out.pos = t;
        out.scale = s;
        return out;
    }

    ages_vec3 transform_position(ages_vec3 p) const { return q * (s * p) + t; }
    ages_vec3 transform_vector(ages_vec3 v) const { return q * (s * v); }
    ages_vec3 transform_vector_no_scale(ages_vec3 v) const { return q * v; }
    ages_vec3 inverse_transform_position(ages_vec3 p) const { return (quat_inverse(q) * (p - t)) * safe_recip(s); }
    ages_vec3 inverse_transform_vector(ages_vec3 v) const { return (quat_inverse(q) * v) * safe_recip(s); }
    ages_vec3 inverse_transform_vector_no_scale(ages_vec3 v) const { return quat_inverse(q) * v; }
    ages_quat transform_rotation(ages_quat r) const { return q * r; }
    ages_quat inverse_transform_rotation(ages_quat r) const { return quat_inverse(q) * r; }

    Transform inverse() const
    {
        const ages_quat qi = quat_inverse(q);
        const ages_vec3 si = safe_recip(s);
        return Transform(qi, qi * (si * -t), si);
    }
    // This transform expressed in `parent`'s space: relative_to(p) * p == *this
    // (exact when p's scale is uniform).
    Transform relative_to(const Transform& parent) const
    {
        const ages_quat qi = quat_inverse(parent.q);
        const ages_vec3 si = safe_recip(parent.s);
        return Transform(quat_normalize(qi * q), (qi * (t - parent.t)) * si, s * si);
    }

    friend Transform operator*(const Transform& a, const Transform& b)  // a then b
    {
        return Transform(quat_normalize(b.q * a.q), b.q * (b.s * a.t) + b.t, a.s * b.s);
    }
};

inline Transform transform_blend(const Transform& a, const Transform& b, float w)
{
    return Transform(quat_nlerp(a.q, b.q, w), dmath::lerp(a.t, b.t, w), dmath::lerp(a.s, b.s, w));
}

}  // namespace anim
}  // namespace ages

#endif
