// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Core/Public/Math/{Vector,Quat,Rotator,TransformVectorized,Box,UnrealMathUtility}.h
//   (behaviour re-expressed from the callers in Engine/Plugins/PCG/Source/PCG)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Double precision vectors, quaternions, transforms and boxes over the ABI structs,
// and Frame: the mapping between host axes and the canonical axes the ported code
// works in, x = space.right, y = space.forward, z = space.up. All ported maths runs
// on canonical values, so results don't depend on the host's up axis or handedness.
#ifndef AGES_PCG_EPIC_MATH_HPP
#define AGES_PCG_EPIC_MATH_HPP

#include <float.h>
#include <stdint.h>
#include <string.h>

#include "ages/ages_pcg.h"
#include "ages/core/dmath.hpp"

namespace ages {
namespace pcg {

using Vec3 = ages_pcg_dvec3;
using Quat = ages_pcg_dquat;
using Xform = ages_pcg_dtransform;
using Box = ages_pcg_dbox;

struct Vec2 { double x, y; };
struct Vec4 { double x, y, z, w; };

constexpr double kSmall = 1.e-8;
constexpr double kKindaSmall = 1.e-4;
constexpr double kPiD = 3.14159265358979323846;

/* ---- scalars -------------------------------------------------------------- */
inline double dmin(double a, double b) { return a < b ? a : b; }
inline double dmax(double a, double b) { return a > b ? a : b; }
inline double dabs(double a) { return __builtin_fabs(a); }
inline double dclamp(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float fclamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline double dlerp(double a, double b, double t) { return a + (b - a) * t; }
inline double dsqrt(double a) { return __builtin_sqrt(a); }
// Written out: the compiler may otherwise call libm, which is not linked.
inline double dtrunc(double a)
{
    if (!(__builtin_fabs(a) < 4503599627370496.0)) return a;  // already whole, or NaN
    return __builtin_copysign(static_cast<double>(static_cast<int64_t>(a)), a);
}
inline double dfloor(double a)
{
    const double t = dtrunc(a);
    return t > a ? t - 1.0 : t;
}
inline double dceil(double a)
{
    const double t = dtrunc(a);
    return t < a ? t + 1.0 : t;
}
inline double dfrac(double a) { return a - dfloor(a); }
inline bool dfinite(double a) { return __builtin_isfinite(a); }
// Saturating double -> int32 (a plain cast is undefined outside the range).
inline int32_t to_i32(double v)
{
    if (!(v > -2147483648.0)) return v != v ? 0 : INT32_MIN;
    if (v >= 2147483647.0) return INT32_MAX;
    return static_cast<int32_t>(v);
}
inline int64_t to_i64(double v)
{
    if (!(v > -9.2e18)) return v != v ? 0 : INT64_MIN;
    if (v >= 9.2e18) return INT64_MAX;
    return static_cast<int64_t>(v);
}

/* ---- vectors -------------------------------------------------------------- */
inline Vec3 v3(double x, double y, double z) { return Vec3{x, y, z}; }
inline Vec3 v3s(double s) { return Vec3{s, s, s}; }
inline Vec3 operator+(Vec3 a, Vec3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
inline Vec3 operator-(Vec3 a, Vec3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
inline Vec3 operator-(Vec3 a) { return v3(-a.x, -a.y, -a.z); }
inline Vec3 operator*(Vec3 a, Vec3 b) { return v3(a.x * b.x, a.y * b.y, a.z * b.z); }
inline Vec3 operator/(Vec3 a, Vec3 b) { return v3(a.x / b.x, a.y / b.y, a.z / b.z); }
inline Vec3 operator*(Vec3 a, double s) { return v3(a.x * s, a.y * s, a.z * s); }
inline Vec3 operator*(double s, Vec3 a) { return a * s; }
inline Vec3 operator/(Vec3 a, double s) { return v3(a.x / s, a.y / s, a.z / s); }
inline double dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
inline double length_sq(Vec3 a) { return dot(a, a); }
inline double length(Vec3 a) { return dsqrt(dot(a, a)); }
inline Vec3 normalize(Vec3 a, Vec3 fallback = Vec3{0, 0, 0})
{
    const double l2 = length_sq(a);
    return l2 > kSmall ? a / dsqrt(l2) : fallback;
}
inline Vec3 vmin(Vec3 a, Vec3 b) { return v3(dmin(a.x, b.x), dmin(a.y, b.y), dmin(a.z, b.z)); }
inline Vec3 vmax(Vec3 a, Vec3 b) { return v3(dmax(a.x, b.x), dmax(a.y, b.y), dmax(a.z, b.z)); }
inline Vec3 vabs(Vec3 a) { return v3(dabs(a.x), dabs(a.y), dabs(a.z)); }
inline Vec3 vlerp(Vec3 a, Vec3 b, double t) { return a + (b - a) * t; }
inline double comp_max(Vec3 a) { return dmax(a.x, dmax(a.y, a.z)); }
inline double comp_min(Vec3 a) { return dmin(a.x, dmin(a.y, a.z)); }
inline double comp(const Vec3& a, int i) { return i == 0 ? a.x : (i == 1 ? a.y : a.z); }
inline double& at(Vec3& a, int i) { return i == 0 ? a.x : (i == 1 ? a.y : a.z); }

/* ---- quaternions ---------------------------------------------------------- */
inline Quat quat_identity() { return Quat{0, 0, 0, 1}; }
inline Quat quat(double x, double y, double z, double w) { return Quat{x, y, z, w}; }
// Rotation b followed by rotation a.
inline Quat qmul(Quat a, Quat b)
{
    return Quat{a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
                a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
                a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline Quat qinverse(Quat q) { return Quat{-q.x, -q.y, -q.z, q.w}; }
inline Quat qnormalize(Quat q)
{
    const double l2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (!(l2 > kSmall)) return quat_identity();
    const double s = 1.0 / dsqrt(l2);
    return Quat{q.x * s, q.y * s, q.z * s, q.w * s};
}
inline Vec3 qrotate(Quat q, Vec3 v)
{
    const Vec3 u = v3(q.x, q.y, q.z);
    const Vec3 t = cross(u, v) * 2.0;
    return v + t * q.w + cross(u, t);
}
inline Vec3 qunrotate(Quat q, Vec3 v) { return qrotate(qinverse(q), v); }
inline Quat qaxis_angle(Vec3 axis, double degrees)
{
    float s, c;
    ages::dmath::sincos(static_cast<float>(degrees * (kPiD / 180.0) * 0.5), &s, &c);
    return Quat{axis.x * s, axis.y * s, axis.z * s, c};
}
// Shortest rotation taking the unit vector `from` to the unit vector `to`.
Quat qbetween(Vec3 from, Vec3 to);
// Normalized linear interpolation on the shortest arc.
Quat qnlerp(Quat a, Quat b, double t);
// Rotation matrix with the given columns (images of x, y, z) -> quaternion.
Quat qfrom_axes(Vec3 cx, Vec3 cy, Vec3 cz);
// Canonical-frame euler angles in degrees: pitch (forward turns up), yaw (forward
// turns right), roll (up turns right), applied roll, then pitch, then yaw.
Quat qfrom_euler(Vec3 pitch_yaw_roll);
Vec3 qto_euler(Quat q);
float atan2_deg(double y, double x);

/* ---- transforms ----------------------------------------------------------- */
inline Xform xform_identity() { return Xform{Quat{0, 0, 0, 1}, Vec3{0, 0, 0}, Vec3{1, 1, 1}}; }
inline Xform xform(Quat r, Vec3 p, Vec3 s) { return Xform{r, p, s}; }
inline Vec3 xpoint(const Xform& t, Vec3 p) { return t.pos + qrotate(t.rot, t.scale * p); }
inline double safe_recip(double s) { return dabs(s) <= kSmall ? 0.0 : 1.0 / s; }
inline Vec3 safe_recip(Vec3 s) { return v3(safe_recip(s.x), safe_recip(s.y), safe_recip(s.z)); }
inline Vec3 xpoint_inverse(const Xform& t, Vec3 p) { return qunrotate(t.rot, p - t.pos) * safe_recip(t.scale); }
// child expressed in parent space (per-axis scale, no shear).
inline Xform xcompose(const Xform& parent, const Xform& child)
{
    return Xform{qnormalize(qmul(parent.rot, child.rot)), xpoint(parent, child.pos), parent.scale * child.scale};
}
// `world` expressed relative to `parent` (inverse of xcompose).
inline Xform xrelative(const Xform& world, const Xform& parent)
{
    const Vec3 inv = safe_recip(parent.scale);
    return Xform{qnormalize(qmul(qinverse(parent.rot), world.rot)),
                 qunrotate(parent.rot, world.pos - parent.pos) * inv, world.scale * inv};
}
inline double det_sign(const Xform& t) { return (t.scale.x * t.scale.y * t.scale.z) < 0 ? -1.0 : 1.0; }

/* ---- boxes (empty when any min > max) ------------------------------------- */
inline Box box(Vec3 lo, Vec3 hi) { return Box{lo, hi}; }
inline Box box_empty() { return Box{{DBL_MAX, DBL_MAX, DBL_MAX}, {-DBL_MAX, -DBL_MAX, -DBL_MAX}}; }
inline Box box_everything() { return Box{{-DBL_MAX, -DBL_MAX, -DBL_MAX}, {DBL_MAX, DBL_MAX, DBL_MAX}}; }
inline bool box_valid(const Box& b) { return b.min.x <= b.max.x && b.min.y <= b.max.y && b.min.z <= b.max.z; }
inline Vec3 box_center(const Box& b) { return (b.min + b.max) * 0.5; }
inline Vec3 box_extent(const Box& b) { return (b.max - b.min) * 0.5; }
inline void box_add(Box& b, Vec3 p) { b.min = vmin(b.min, p); b.max = vmax(b.max, p); }
inline Box box_union(const Box& a, const Box& b)
{
    if (!box_valid(a)) return b;
    if (!box_valid(b)) return a;
    return Box{vmin(a.min, b.min), vmax(a.max, b.max)};
}
// Touching boxes intersect.
inline bool box_intersects(const Box& a, const Box& b)
{
    return a.min.x <= b.max.x && b.min.x <= a.max.x && a.min.y <= b.max.y && b.min.y <= a.max.y &&
           a.min.z <= b.max.z && b.min.z <= a.max.z;
}
inline Box box_overlap(const Box& a, const Box& b)
{
    if (!box_valid(a) || !box_valid(b) || !box_intersects(a, b)) return box_empty();
    return Box{vmax(a.min, b.min), vmin(a.max, b.max)};
}
inline bool box_contains(const Box& b, Vec3 p)  // inclusive
{
    return p.x >= b.min.x && p.x <= b.max.x && p.y >= b.min.y && p.y <= b.max.y && p.z >= b.min.z && p.z <= b.max.z;
}
inline double box_volume(const Box& b)
{
    return box_valid(b) ? (b.max.x - b.min.x) * (b.max.y - b.min.y) * (b.max.z - b.min.z) : 0.0;
}
Box box_transform(const Box& b, const Xform& t);

/* ---- host frame ------------------------------------------------------------ */
// Maps between host coordinates and canonical (right, forward, up) coordinates.
// The basis is orthonormal; det is -1 when it reflects.
struct Frame {
    Vec3 r, f, u;
    double det;

    static Frame from_space(const ages_space& s)
    {
        Frame fr;
        fr.r = v3(s.right.x, s.right.y, s.right.z);
        fr.f = v3(s.forward.x, s.forward.y, s.forward.z);
        fr.u = v3(s.up.x, s.up.y, s.up.z);
        fr.det = dot(cross(fr.r, fr.f), fr.u) < 0 ? -1.0 : 1.0;
        return fr;
    }
    Vec3 to_c(Vec3 h) const { return v3(dot(h, r), dot(h, f), dot(h, u)); }
    Vec3 to_h(Vec3 c) const { return r * c.x + f * c.y + u * c.z; }
    // Per-local-axis magnitudes (scale, extents): permuted, never negated.
    Vec3 scale_to_c(Vec3 h) const { return v3(dot(h, vabs(r)), dot(h, vabs(f)), dot(h, vabs(u))); }
    Vec3 scale_to_h(Vec3 c) const { return vabs(r) * c.x + vabs(f) * c.y + vabs(u) * c.z; }
    Quat to_c(Quat q) const
    {
        const Vec3 a = to_c(v3(q.x, q.y, q.z)) * det;
        return Quat{a.x, a.y, a.z, q.w};
    }
    Quat to_h(Quat q) const
    {
        const Vec3 a = to_h(v3(q.x, q.y, q.z)) * det;
        return Quat{a.x, a.y, a.z, q.w};
    }
    Xform to_c(const Xform& t) const { return Xform{to_c(t.rot), to_c(t.pos), scale_to_c(t.scale)}; }
    Xform to_h(const Xform& t) const { return Xform{to_h(t.rot), to_h(t.pos), scale_to_h(t.scale)}; }
    // Boxes (world or local): corners may swap where an axis is negated.
    Box to_c(const Box& b) const
    {
        if (!box_valid(b)) return box_empty();
        const Vec3 a = to_c(b.min), c = to_c(b.max);
        return Box{vmin(a, c), vmax(a, c)};
    }
    Box to_h(const Box& b) const
    {
        if (!box_valid(b)) return box_empty();
        const Vec3 a = to_h(b.min), c = to_h(b.max);
        return Box{vmin(a, c), vmax(a, c)};
    }
};

}  // namespace pcg
}  // namespace ages

#endif
