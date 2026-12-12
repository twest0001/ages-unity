// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Maths used by ages_motion that dmath does not have: deterministic exp/log/pow,
// component-wise vector helpers, quaternion logarithms and transform inverses.
// Nothing here assumes an up axis or handedness.
#ifndef AGES_MOTION_MATHX_HPP
#define AGES_MOTION_MATHX_HPP

#include <stdint.h>

#include "ages/core/dmath.hpp"

namespace ages {
namespace motion {
namespace mathx {

constexpr float kPi = dmath::kPi;
constexpr float kLn2 = 0.69314718056f;

/* ---- scalars -------------------------------------------------------------- */
inline float minf(float a, float b) { return a < b ? a : b; }
inline float maxf(float a, float b) { return a > b ? a : b; }
inline float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
inline float absf(float x) { return __builtin_fabsf(x); }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline bool finitef(float x) { return __builtin_isfinite(x); }

// e^x, series after range reduction. 0 below -87, saturates above 88.
inline float exp(float x)
{
    if (!(x == x)) return x;
    if (x < -87.0f) return 0.0f;
    if (x > 88.0f) x = 88.0f;
    const float k = __builtin_floorf(x * 1.44269504089f + 0.5f);
    const float r = (x - k * 0.693145751953125f) - k * 1.42860677e-6f;
    const float p = 1.0f + r * (1.0f + r * (0.5f + r * (0.16666667163f + r * (0.04166666790f +
                    r * (0.00833333377f + r * (0.00138888892f + r * 0.00019841270f))))));
    uint32_t bits = static_cast<uint32_t>(static_cast<int32_t>(k) + 127) << 23;
    float two_k;
    __builtin_memcpy(&two_k, &bits, sizeof two_k);
    return p * two_k;
}

// Natural logarithm of a positive finite number; -87 for anything not above 0.
inline float log(float x)
{
    if (!(x > 1.1754944e-38f)) return -87.0f;
    uint32_t bits;
    __builtin_memcpy(&bits, &x, sizeof bits);
    int32_t e = static_cast<int32_t>((bits >> 23) & 0xffu) - 127;
    bits = (bits & 0x007fffffu) | 0x3f800000u;
    float m;
    __builtin_memcpy(&m, &bits, sizeof m);
    if (m > 1.41421356f) { m *= 0.5f; ++e; }
    const float s = (m - 1.0f) / (m + 1.0f);
    const float s2 = s * s;
    const float series = 2.0f * s * (1.0f + s2 * (0.33333333f + s2 * (0.2f + s2 * (0.14285714f + s2 * 0.11111111f))));
    return series + static_cast<float>(e) * kLn2;
}

inline float pow(float base, float exponent)
{
    if (!(base > 0.0f)) return exponent == 0.0f ? 1.0f : 0.0f;
    return exp(exponent * log(base));
}

/* ---- vectors -------------------------------------------------------------- */
inline ages_vec3 splat(float v) { return ages_vec3{v, v, v}; }
template <class F>
inline ages_vec3 map(ages_vec3 a, F f) { return ages_vec3{f(a.x), f(a.y), f(a.z)}; }
template <class F>
inline ages_vec3 zip(ages_vec3 a, ages_vec3 b, F f) { return ages_vec3{f(a.x, b.x), f(a.y, b.y), f(a.z, b.z)}; }
template <class F>
inline ages_vec3 zip3(ages_vec3 a, ages_vec3 b, ages_vec3 c, F f)
{
    return ages_vec3{f(a.x, b.x, c.x), f(a.y, b.y, c.y), f(a.z, b.z, c.z)};
}
inline ages_vec3 clamp_size(ages_vec3 v, float max_size)
{
    const float sq = dmath::length_sq(v);
    if (sq > max_size * max_size && sq > 0.0f) return dmath::scale(v, max_size / dmath::sqrt(sq));
    return v;
}
inline bool finite3(ages_vec3 a) { return finitef(a.x) && finitef(a.y) && finitef(a.z); }

/* ---- quaternions ---------------------------------------------------------- */
inline float quat_dot(ages_quat a, ages_quat b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
inline ages_quat quat_neg(ages_quat q) { return ages_quat{-q.x, -q.y, -q.z, -q.w}; }
// q or -q, whichever lies in the same hemisphere as `ref`.
inline ages_quat quat_near(ages_quat q, ages_quat ref) { return quat_dot(q, ref) < 0.0f ? quat_neg(q) : q; }
inline ages_vec3 quat_xyz(ages_quat q) { return ages_vec3{q.x, q.y, q.z}; }

// Angle of a unit quaternion about its axis, wrapped to (-pi, pi].
inline float unwind(float radians)
{
    while (radians > kPi) radians -= dmath::kTwoPi;
    while (radians < -kPi) radians += dmath::kTwoPi;
    return radians;
}

// axis * angle of a unit quaternion (angle in [0, 2 pi) when w < 0).
inline ages_vec3 quat_to_rotation_vector(ages_quat q)
{
    const ages_vec3 v = quat_xyz(q);
    const float len = dmath::length(v);
    if (len < 1e-8f) return dmath::scale(v, 2.0f);
    return dmath::scale(v, 2.0f * dmath::atan2(len, q.w) / len);
}

inline ages_quat quat_from_rotation_vector(ages_vec3 rv)
{
    const ages_vec3 h = dmath::scale(rv, 0.5f);
    const float angle = dmath::length(h);
    float s, c;
    dmath::sincos(angle, &s, &c);
    const float k = angle >= 1e-8f ? s / angle : 1.0f;
    return ages_quat{h.x * k, h.y * k, h.z * k, c};
}

// Unit axis and angle in (-pi, pi], made non-negative by flipping the axis.
// A quaternion with no rotation gives a zero axis and zero angle.
inline void quat_to_axis_angle(ages_quat q, ages_vec3* axis, float* angle)
{
    const ages_vec3 v = quat_xyz(q);
    const float len = dmath::length(v);
    if (len < 1e-8f) {
        *axis = splat(0.0f);
        *angle = 0.0f;
        return;
    }
    ages_vec3 a = dmath::scale(v, 1.0f / len);
    float t = unwind(2.0f * dmath::atan2(len, q.w));
    if (t < 0.0f) {
        a = dmath::scale(a, -1.0f);
        t = -t;
    }
    *axis = a;
    *angle = t;
}

// Signed rotation of q about a unit axis (swing-twist), in (-pi, pi].
inline float quat_twist_angle(ages_quat q, ages_vec3 axis)
{
    return unwind(2.0f * dmath::atan2(dmath::dot(axis, quat_xyz(q)), q.w));
}

/* ---- transforms ----------------------------------------------------------- *
 * dmath::transform_compose(parent, child) expresses `child` in the parent space. */
inline ages_transform transform_identity()
{
    ages_transform t = {};
    t.rot = dmath::quat_identity();
    t.scale = splat(1.0f);
    return t;
}
inline float safe_reciprocal(float x) { return absf(x) > 1e-8f ? 1.0f / x : 0.0f; }
// `x` expressed in the space of `frame`: compose(frame, relative_to(frame, x)) == x.
inline ages_transform relative_to(const ages_transform& frame, const ages_transform& x)
{
    const ages_quat inv = dmath::quat_conjugate(frame.rot);
    const ages_vec3 inv_scale = map(frame.scale, safe_reciprocal);
    ages_transform out = {};
    out.rot = dmath::quat_mul(inv, x.rot);
    out.pos = dmath::mul(dmath::quat_rotate(inv, dmath::sub(x.pos, frame.pos)), inv_scale);
    out.scale = dmath::mul(x.scale, inv_scale);
    return out;
}

}  // namespace mathx
}  // namespace motion
}  // namespace ages

#endif
