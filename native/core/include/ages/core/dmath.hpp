// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ages::dmath: deterministic maths. sin/cos/atan2 are our own series (the C
// libraries of Linux and Windows differ in the last bits); sqrt is the IEEE
// instruction. Build without fast-math and with -ffp-contract=off.
// Nothing here assumes an up axis or handedness.
#ifndef AGES_CORE_DMATH_HPP
#define AGES_CORE_DMATH_HPP

#include "ages/ages_abi.h"

namespace ages {
namespace dmath {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

inline float sqrt(float x) { return __builtin_sqrtf(x); }
void sincos(float radians, float* out_sin, float* out_cos);  // NaN for NaN or infinity
float sin(float radians);
float cos(float radians);
float atan2(float y, float x);  // atan2(0, 0) is 0

/* ---- vectors ------------------------------------------------------------- */
inline ages_vec3 v3(float x, float y, float z) { return ages_vec3{x, y, z}; }
inline ages_vec3 add(ages_vec3 a, ages_vec3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
inline ages_vec3 sub(ages_vec3 a, ages_vec3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
inline ages_vec3 scale(ages_vec3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
inline ages_vec3 mul(ages_vec3 a, ages_vec3 b) { return v3(a.x * b.x, a.y * b.y, a.z * b.z); }
inline float dot(ages_vec3 a, ages_vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline ages_vec3 cross(ages_vec3 a, ages_vec3 b)
{
    return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
inline float length_sq(ages_vec3 a) { return dot(a, a); }
inline float length(ages_vec3 a) { return sqrt(dot(a, a)); }
inline float distance_sq(ages_vec3 a, ages_vec3 b) { return length_sq(sub(a, b)); }
inline float distance(ages_vec3 a, ages_vec3 b) { return sqrt(distance_sq(a, b)); }
inline ages_vec3 normalize(ages_vec3 a, ages_vec3 fallback = ages_vec3{0.0f, 0.0f, 0.0f})
{
    const float l = length(a);
    return l > 1e-12f ? scale(a, 1.0f / l) : fallback;
}
inline ages_vec3 lerp(ages_vec3 a, ages_vec3 b, float t) { return add(a, scale(sub(b, a), t)); }

/* ---- quaternions (x, y, z, w) -------------------------------------------- */
inline ages_quat quat_identity() { return ages_quat{0.0f, 0.0f, 0.0f, 1.0f}; }
// Rotation b followed by rotation a.
inline ages_quat quat_mul(ages_quat a, ages_quat b)
{
    return ages_quat{a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
                     a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                     a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
                     a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline ages_quat quat_conjugate(ages_quat q) { return ages_quat{-q.x, -q.y, -q.z, q.w}; }
inline ages_quat quat_normalize(ages_quat q)
{
    const float l = sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (!(l > 1e-12f)) return quat_identity();
    const float s = 1.0f / l;
    return ages_quat{q.x * s, q.y * s, q.z * s, q.w * s};
}
// q must be unit length.
inline ages_vec3 quat_rotate(ages_quat q, ages_vec3 v)
{
    const ages_vec3 u = v3(q.x, q.y, q.z);
    const ages_vec3 t = scale(cross(u, v), 2.0f);
    return add(add(v, scale(t, q.w)), cross(u, t));
}
// Right-hand-rule rotation of `radians` about a unit axis, in the host's own axes.
inline ages_quat quat_axis_angle(ages_vec3 axis, float radians)
{
    float s, c;
    sincos(radians * 0.5f, &s, &c);
    return ages_quat{axis.x * s, axis.y * s, axis.z * s, c};
}

/* ---- transforms ----------------------------------------------------------- */
inline ages_vec3 transform_point(const ages_transform& t, ages_vec3 p)
{
    return add(t.pos, quat_rotate(t.rot, mul(t.scale, p)));
}
// child expressed in the parent's space (scale is applied per axis, without shear).
inline ages_transform transform_compose(const ages_transform& parent, const ages_transform& child)
{
    ages_transform out = {};
    out.rot = quat_mul(parent.rot, child.rot);
    out.pos = transform_point(parent, child.pos);
    out.scale = mul(parent.scale, child.scale);
    return out;
}

}  // namespace dmath
}  // namespace ages

#endif
