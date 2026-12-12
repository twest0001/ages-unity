// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosCore/Public/Chaos/Vector.h, Rotation.h, Transform.h, AABB.h,
//           Raycasts.h; ChaosCore/Private/Rotation.cpp; ChaosCore/Private/Chaos/AABB.cpp;
//           Core/Public/Math/Quat.h, TransformNonVectorized.h (semantics)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Scalar implementations of ages/phys/math.hpp. Trig and sqrt are deterministic.

#include "ages/phys/math.hpp"

#include <float.h>

#include "systems/phys/common/dmath64.hpp"

namespace ages {
namespace phys {

// ---- TVec3 -----------------------------------------------------------------

template <class T>
T TVec3<T>::size() const
{
    return dm::sqrt(size_squared());
}

template <class T>
TVec3<T> TVec3<T>::get_safe_normal(T tolerance) const
{
    const T s = size_squared();
    if (!(s > tolerance)) return TVec3<T>();
    const T inv = T(1) / dm::sqrt(s);
    return TVec3<T>(x * inv, y * inv, z * inv);
}

template <class T>
TVec3<T> TVec3<T>::get_orthogonal_vector() const
{
    const T ax = dm::abs(x), ay = dm::abs(y), az = dm::abs(z);
    if (ax <= ay && ax <= az) return TVec3<T>(0, z, -y);
    if (az <= ax && az <= ay) return TVec3<T>(y, -x, 0);
    return TVec3<T>(-z, 0, x);
}

template <class T>
T TVec3<T>::max_abs() const
{
    const T ax = dm::abs(x), ay = dm::abs(y), az = dm::abs(z);
    const T m = ax > ay ? ax : ay;
    return m > az ? m : az;
}

template struct TVec3<RealDouble>;
template struct TVec3<RealSingle>;

// ---- TRotation3 --------------------------------------------------------------

template <class T>
TRotation3<T> TRotation3<T>::from_axis_angle(const TVec3<T>& unit_axis, T radians)
{
    double s, c;
    dm::sincos(0.5 * double(radians), &s, &c);
    return TRotation3<T>(T(s * double(unit_axis.x)), T(s * double(unit_axis.y)), T(s * double(unit_axis.z)), T(c));
}

template <class T>
TRotation3<T> TRotation3<T>::from_rotated_vector(const TVec3<T>& rotation_vector)
{
    const double half = 0.5 * double(rotation_vector.size());
    double s, c;
    dm::sincos(half, &s, &c);
    const double sinc = dm::abs(half) > 1e-8 ? s / half : 1.0;
    const T k = T(0.5 * sinc);
    return TRotation3<T>(k * rotation_vector.x, k * rotation_vector.y, k * rotation_vector.z, T(c));
}

template <class T>
TRotation3<T> TRotation3<T>::integrate_rotation_with_angular_velocity(const TRotation3<T>& r, const TVec3<T>& w, T dt)
{
    const TRotation3<T> d = TRotation3<T>(w.x, w.y, w.z, 0) * r;
    const T k = dt * T(0.5);
    return TRotation3<T>(r.x + d.x * k, r.y + d.y * k, r.z + d.z * k, r.w + d.w * k).get_normalized();
}

template <class T>
TVec3<T> TRotation3<T>::rotate_vector(const TVec3<T>& v) const
{
    const TVec3<T> q(x, y, z);
    const TVec3<T> t = TVec3<T>::cross(q, v) * T(2);
    return v + t * w + TVec3<T>::cross(q, t);
}

template <class T>
TVec3<T> TRotation3<T>::unrotate_vector(const TVec3<T>& v) const
{
    const TVec3<T> q(-x, -y, -z);
    const TVec3<T> t = TVec3<T>::cross(q, v) * T(2);
    return v + t * w + TVec3<T>::cross(q, t);
}

template <class T>
TRotation3<T> TRotation3<T>::get_normalized() const
{
    const T s = size_squared();
    if (!(s >= T(kSmallNumber))) return TRotation3<T>();
    const T inv = T(1) / dm::sqrt(s);
    return TRotation3<T>(x * inv, y * inv, z * inv, w * inv);
}

template struct TRotation3<RealDouble>;
template struct TRotation3<RealSingle>;

// ---- RigidTransform3 -----------------------------------------------------------

namespace {

Real safe_reciprocal(Real s) { return dm::abs(s) <= kSmallNumber ? Real(0) : Real(1) / s; }

Vec3 safe_scale_reciprocal(const Vec3& s)
{
    return Vec3(safe_reciprocal(s.x), safe_reciprocal(s.y), safe_reciprocal(s.z));
}

}  // namespace

Vec3 RigidTransform3::transform_position(const Vec3& p) const { return rotation.rotate_vector(scale * p) + translation; }
Vec3 RigidTransform3::transform_position_no_scale(const Vec3& p) const { return rotation.rotate_vector(p) + translation; }
Vec3 RigidTransform3::transform_vector(const Vec3& v) const { return rotation.rotate_vector(scale * v); }
Vec3 RigidTransform3::transform_vector_no_scale(const Vec3& v) const { return rotation.rotate_vector(v); }

Vec3 RigidTransform3::inverse_transform_position(const Vec3& p) const
{
    return rotation.unrotate_vector(p - translation) * safe_scale_reciprocal(scale);
}
Vec3 RigidTransform3::inverse_transform_position_no_scale(const Vec3& p) const
{
    return rotation.unrotate_vector(p - translation);
}
Vec3 RigidTransform3::inverse_transform_vector_no_scale(const Vec3& v) const { return rotation.unrotate_vector(v); }

RigidTransform3 RigidTransform3::inverse() const
{
    RigidTransform3 out;
    out.rotation = rotation.inverse();
    out.scale = safe_scale_reciprocal(scale);
    out.translation = out.rotation.rotate_vector(out.scale * (-translation));
    return out;
}

RigidTransform3 RigidTransform3::get_relative_transform(const RigidTransform3& other) const
{
    const Vec3 recip = safe_scale_reciprocal(other.scale);
    const Rotation3 inv = other.rotation.inverse();
    RigidTransform3 out;
    out.scale = scale * recip;
    out.rotation = inv * rotation;
    out.translation = inv.rotate_vector(translation - other.translation) * recip;
    return out;
}

RigidTransform3 operator*(const RigidTransform3& a, const RigidTransform3& b)
{
    RigidTransform3 out;
    out.rotation = b.rotation * a.rotation;
    out.translation = b.rotation.rotate_vector(b.scale * a.translation) + b.translation;
    out.scale = a.scale * b.scale;
    return out;
}

// ---- Matrix33 -------------------------------------------------------------------

Matrix33 Matrix33::identity() { return diagonal(Vec3(1, 1, 1)); }

Matrix33 Matrix33::diagonal(const Vec3& d)
{
    Matrix33 out = {};
    out.m[0][0] = d.x;
    out.m[1][1] = d.y;
    out.m[2][2] = d.z;
    return out;
}

// ---- TAABB3 ------------------------------------------------------------------------

namespace {
template <class T> constexpr T huge_value();
template <> constexpr double huge_value<double>() { return DBL_MAX; }
template <> constexpr float huge_value<float>() { return FLT_MAX; }
}  // namespace

template <class T>
TAABB3<T> TAABB3<T>::empty_aabb()
{
    const T h = huge_value<T>();
    return TAABB3<T>{TVec3<T>(h, h, h), TVec3<T>(-h, -h, -h)};
}

template <class T>
TAABB3<T> TAABB3<T>::full_aabb()
{
    const T h = huge_value<T>();
    return TAABB3<T>{TVec3<T>(-h, -h, -h), TVec3<T>(h, h, h)};
}

template <class T>
void TAABB3<T>::grow_to_include(const TVec3<T>& p)
{
    if (p.x < min.x) min.x = p.x;
    if (p.y < min.y) min.y = p.y;
    if (p.z < min.z) min.z = p.z;
    if (p.x > max.x) max.x = p.x;
    if (p.y > max.y) max.y = p.y;
    if (p.z > max.z) max.z = p.z;
}

template <class T>
void TAABB3<T>::grow_to_include(const TAABB3<T>& b)
{
    if (b.is_empty()) return;
    grow_to_include(b.min);
    grow_to_include(b.max);
}

template <class T>
void TAABB3<T>::thicken(T thickness)
{
    const TVec3<T> t(thickness, thickness, thickness);
    min -= t;
    max += t;
}

template <class T>
void TAABB3<T>::thicken_symmetrically(const TVec3<T>& v)
{
    const TVec3<T> a(dm::abs(v.x), dm::abs(v.y), dm::abs(v.z));
    min -= a;
    max += a;
}

template <class T>
bool TAABB3<T>::contains(const TVec3<T>& p) const
{
    return !(p.x < min.x || p.x > max.x || p.y < min.y || p.y > max.y || p.z < min.z || p.z > max.z);
}

template <class T>
TAABB3<T> TAABB3<T>::transformed_aabb(const RigidTransform3& tm) const
{
    const T h = huge_value<T>();
    if (is_empty() || (min.x <= -h && max.x >= h)) return *this;

    // Per-axis extents of the rotated, scaled box (TransformedAABBHelper).
    const Vec3 column[3] = {tm.rotation.rotate_vector(Vec3(tm.scale.x, 0, 0)),
                            tm.rotation.rotate_vector(Vec3(0, tm.scale.y, 0)),
                            tm.rotation.rotate_vector(Vec3(0, 0, tm.scale.z))};
    Vec3 lo = tm.translation;
    Vec3 hi = tm.translation;
    for (int32_t i = 0; i < 3; ++i) {
        for (int32_t j = 0; j < 3; ++j) {
            const Real a = column[j][i] * Real(min[j]);
            const Real b = column[j][i] * Real(max[j]);
            lo[i] += a < b ? a : b;
            hi[i] += a < b ? b : a;
        }
    }
    return TAABB3<T>{TVec3<T>(lo), TVec3<T>(hi)};
}

template <class T>
bool TAABB3<T>::raycast_fast(const TVec3<T>& start, const TVec3<T>& dir, const TVec3<T>& inv_dir,
                             const bool* parallel, T length, T inv_length, T& out_time, TVec3<T>& out_position) const
{
    (void)inv_length;
    const TVec3<T> to_min = min - start;
    const TVec3<T> to_max = max - start;
    T latest_start = 0;
    T earliest_end = huge_value<T>();
    for (int32_t axis = 0; axis < 3; ++axis) {
        T t1, t2;
        if (parallel[axis]) {
            if (to_min[axis] > 0 || to_max[axis] < 0) return false;
            t1 = 0;
            t2 = huge_value<T>();
        } else {
            t1 = to_min[axis] * inv_dir[axis];
            t2 = to_max[axis] * inv_dir[axis];
        }
        if (t1 > t2) {
            const T swap = t1;
            t1 = t2;
            t2 = swap;
        }
        if (t1 > latest_start) latest_start = t1;
        if (t2 < earliest_end) earliest_end = t2;
        if (latest_start > earliest_end) return false;
    }
    if (latest_start > length || earliest_end < 0) return false;
    out_time = latest_start;
    out_position = start + dir * latest_start;
    return true;
}

template struct TAABB3<RealDouble>;
template struct TAABB3<RealSingle>;

}  // namespace phys
}  // namespace ages
