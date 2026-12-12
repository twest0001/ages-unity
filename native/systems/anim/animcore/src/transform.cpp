// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "ages/animcore/transform.hpp"

namespace ages {
namespace anim {

ages_quat quat_nlerp(ages_quat a, ages_quat b, float t)
{
    const ages_quat c = quat_closest(b, a);
    const float u = 1.0f - t;
    return quat_normalize(ages_quat{a.x * u + c.x * t, a.y * u + c.y * t, a.z * u + c.z * t, a.w * u + c.w * t});
}

ages_quat quat_slerp(ages_quat a, ages_quat b, float t)
{
    const ages_quat c = quat_closest(b, a);
    const float d = quat_dot(a, c);
    if (d > 0.9995f) return quat_nlerp(a, c, t);
    const float theta = det_acos(d);
    const float inv = 1.0f / dmath::sin(theta);
    const float wa = dmath::sin((1.0f - t) * theta) * inv;
    const float wb = dmath::sin(t * theta) * inv;
    return quat_normalize(ages_quat{a.x * wa + c.x * wb, a.y * wa + c.y * wb, a.z * wa + c.z * wb, a.w * wa + c.w * wb});
}

ages_quat quat_from_to(ages_vec3 from, ages_vec3 to)
{
    const float d = dmath::dot(from, to);
    if (d < -0.999999f) {
        ages_vec3 axis = dmath::cross(from, ages_vec3{1.0f, 0.0f, 0.0f});
        if (dmath::length_sq(axis) < 1e-6f) axis = dmath::cross(from, ages_vec3{0.0f, 1.0f, 0.0f});
        axis = dmath::normalize(axis);
        return ages_quat{axis.x, axis.y, axis.z, 0.0f};
    }
    const ages_vec3 c = dmath::cross(from, to);
    return quat_normalize(ages_quat{c.x, c.y, c.z, 1.0f + d});
}

void quat_to_axis_angle(ages_quat q, ages_vec3* out_axis, float* out_angle)
{
    if (q.w < 0.0f) q = quat_negate(q);
    const ages_vec3 v = {q.x, q.y, q.z};
    const float len = dmath::length(v);
    if (len <= kSmall) {
        *out_axis = ages_vec3{0.0f, 0.0f, 0.0f};
        *out_angle = 0.0f;
        return;
    }
    *out_axis = v * (1.0f / len);
    *out_angle = 2.0f * dmath::atan2(len, q.w);
}

ages_vec3 quat_to_rotation_vector(ages_quat q)
{
    ages_vec3 axis;
    float angle;
    quat_to_axis_angle(q, &axis, &angle);
    return axis * angle;
}

ages_quat quat_from_rotation_vector(ages_vec3 v)
{
    const float angle = dmath::length(v);
    if (angle <= kSmall) return quat_normalize(ages_quat{v.x * 0.5f, v.y * 0.5f, v.z * 0.5f, 1.0f});
    return dmath::quat_axis_angle(v * (1.0f / angle), angle);
}

float quat_angle_between(ages_quat a, ages_quat b)
{
    const ages_quat d = dmath::quat_mul(dmath::quat_conjugate(a), b);
    return 2.0f * dmath::atan2(dmath::length(ages_vec3{d.x, d.y, d.z}), absf(d.w));
}

void quat_swing_twist(ages_quat q, ages_vec3 axis, ages_quat* out_swing, ages_quat* out_twist)
{
    const ages_vec3 p = axis * dmath::dot(ages_vec3{q.x, q.y, q.z}, axis);
    const ages_quat t = {p.x, p.y, p.z, q.w};
    const ages_quat twist = quat_dot(t, t) > 1e-12f ? quat_normalize(t) : quat_identity();
    if (out_twist) *out_twist = twist;
    if (out_swing) *out_swing = quat_normalize(q * quat_inverse(twist));
}

ages_quat euler_bone_local(float pitch_y, float yaw_z, float roll_x)
{
    float sp, cp, sy, cy, sr, cr;
    dmath::sincos(pitch_y * 0.5f, &sp, &cp);
    dmath::sincos(yaw_z * 0.5f, &sy, &cy);
    dmath::sincos(roll_x * 0.5f, &sr, &cr);
    return ages_quat{cr * sp * sy - sr * cp * cy,
                     -cr * sp * cy - sr * cp * sy,
                     cr * cp * sy - sr * sp * cy,
                     cr * cp * cy + sr * sp * sy};
}

void quat_to_euler_bone_local(ages_quat q, float* pitch_y, float* yaw_z, float* roll_x)
{
    // Elements of the rotation matrix of Rz(yaw) Ry(-pitch) Rx(-roll).
    const float m00 = 1.0f - 2.0f * (q.y * q.y + q.z * q.z);
    const float m01 = 2.0f * (q.x * q.y - q.w * q.z);
    const float m10 = 2.0f * (q.x * q.y + q.w * q.z);
    const float m11 = 1.0f - 2.0f * (q.x * q.x + q.z * q.z);
    const float m20 = 2.0f * (q.x * q.z - q.w * q.y);
    const float m21 = 2.0f * (q.y * q.z + q.w * q.x);
    const float m22 = 1.0f - 2.0f * (q.x * q.x + q.y * q.y);
    float pitch, yaw, roll;
    if (absf(m20) > 0.999999f) {  // pitch at +-90 degrees: only yaw -+ roll is defined
        pitch = m20 > 0.0f ? kPi * 0.5f : -kPi * 0.5f;
        yaw = dmath::atan2(-m01, m11);
        roll = 0.0f;
    } else {
        pitch = det_asin(m20);
        yaw = dmath::atan2(m10, m00);
        roll = -dmath::atan2(m21, m22);
    }
    if (pitch_y) *pitch_y = pitch;
    if (yaw_z) *yaw_z = yaw;
    if (roll_x) *roll_x = roll;
}

}  // namespace anim
}  // namespace ages
