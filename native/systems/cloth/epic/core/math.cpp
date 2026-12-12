// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Core/Public/Math/Quat.h, Private/Math/UnrealMath.cpp (TQuat::Slerp_NotNormalized),
//   Public/Math/TransformNonVectorized.h, Engine/Source/Runtime/Experimental/ChaosCore/Public/Chaos/Vector.h,
//   AABB.h, Matrix.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// AGES changes: scalar float only; sin/cos from ages::dmath and acos from cloth's
// deterministic cmath; transforms assume no mirrored (negative) scale.

#include "ages/cloth/math.hpp"

#include "ages/core/dmath.hpp"
#include "cmath.hpp"

namespace ages {
namespace cloth {

namespace {

inline Real safe_reciprocal(Real s) { return (s > kSmallNumber || s < -kSmallNumber) ? Real(1) / s : Real(0); }
inline Vec3 safe_scale_reciprocal(const Vec3& s)
{
    return Vec3(safe_reciprocal(s.x), safe_reciprocal(s.y), safe_reciprocal(s.z));
}

}  // namespace

Real Vec3::size() const { return dmath::sqrt(size_squared()); }

Vec3 Vec3::get_safe_normal(Real tolerance) const
{
    const Real square_sum = size_squared();
    if (square_sum == Real(1)) return *this;
    if (square_sum < tolerance) return Vec3(0);
    return *this * (Real(1) / dmath::sqrt(square_sum));
}

Vec3 Vec3::get_unsafe_normal() const { return *this * (Real(1) / dmath::sqrt(size_squared())); }

Real Vec3::safe_normalize(Real epsilon)
{
    const Real square_sum = size_squared();
    if (square_sum < epsilon) {
        *this = Vec3(1, 0, 0);  // AGES-AXIS-OK: arbitrary unit vector for a zero input (5.9 AxisVector(0))
        return Real(0);
    }
    const Real length = dmath::sqrt(square_sum);
    *this = *this / length;
    return length;
}

Rotation3 Rotation3::operator*(const Rotation3& b) const
{
    return Rotation3{w * b.x + x * b.w + y * b.z - z * b.y,
                     w * b.y - x * b.z + y * b.w + z * b.x,
                     w * b.z + x * b.y - y * b.x + z * b.w,
                     w * b.w - x * b.x - y * b.y - z * b.z};
}

Vec3 Rotation3::rotate_vector(const Vec3& v) const
{
    const Vec3 q(x, y, z);
    const Vec3 t = Vec3::cross(q, v) * Real(2);
    return v + t * w + Vec3::cross(q, t);
}

Vec3 Rotation3::unrotate_vector(const Vec3& v) const
{
    const Vec3 q(-x, -y, -z);
    const Vec3 t = Vec3::cross(q, v) * Real(2);
    return v + t * w + Vec3::cross(q, t);
}

Real Rotation3::get_angle() const { return Real(2) * acosf_d(w); }

Vec3 Rotation3::get_rotation_axis() const
{
    const Real square_sum = x * x + y * y + z * z;
    if (square_sum < kSmallNumber) return Vec3(1, 0, 0);  // AGES-AXIS-OK: arbitrary axis for the identity (FQuat)
    const Real scale = Real(1) / dmath::sqrt(square_sum);
    return Vec3(x * scale, y * scale, z * scale);
}

Rotation3 Rotation3::slerp(const Rotation3& a, const Rotation3& b, Real t)
{
    Real raw_cosom = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    const Real sign = raw_cosom >= 0 ? Real(1) : Real(-1);
    raw_cosom *= sign;
    Real scale0 = Real(1) - t;
    Real scale1 = t * sign;
    if (raw_cosom < Real(0.9999)) {
        const Real omega = acosf_d(raw_cosom);
        const Real inv_sin = Real(1) / dmath::sin(omega);
        scale0 = dmath::sin(scale0 * omega) * inv_sin;
        scale1 = dmath::sin(scale1 * omega) * inv_sin;
    }
    Rotation3 r{scale0 * a.x + scale1 * b.x, scale0 * a.y + scale1 * b.y, scale0 * a.z + scale1 * b.z,
                scale0 * a.w + scale1 * b.w};
    const Real square_sum = r.x * r.x + r.y * r.y + r.z * r.z + r.w * r.w;
    if (square_sum < kSmallNumber) return identity();
    const Real scale = Real(1) / dmath::sqrt(square_sum);
    return Rotation3{r.x * scale, r.y * scale, r.z * scale, r.w * scale};
}

Rotation3 Rotation3::from_axis_angle(const Vec3& unit_axis, Real radians)
{
    float s, c;
    dmath::sincos(Real(0.5) * radians, &s, &c);
    return Rotation3{s * unit_axis.x, s * unit_axis.y, s * unit_axis.z, c};
}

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

RigidTransform3 RigidTransform3::operator*(const RigidTransform3& parent) const
{
    RigidTransform3 r;
    r.rotation = parent.rotation * rotation;
    r.scale = scale * parent.scale;
    r.translation = parent.rotation.rotate_vector(parent.scale * translation) + parent.translation;
    return r;
}

RigidTransform3 RigidTransform3::inverse() const
{
    RigidTransform3 r;
    r.rotation = rotation.inverse();
    r.scale = safe_scale_reciprocal(scale);
    r.translation = r.rotation.rotate_vector(r.scale * -translation);
    return r;
}

RigidTransform3 RigidTransform3::get_relative_transform(const RigidTransform3& other) const
{
    const Vec3 inv_scale = safe_scale_reciprocal(other.scale);
    const Rotation3 inv_rotation = other.rotation.inverse();
    RigidTransform3 r;
    r.scale = scale * inv_scale;
    r.rotation = inv_rotation * rotation;
    r.translation = inv_rotation.rotate_vector(translation - other.translation) * inv_scale;
    return r;
}

AABB3 AABB3::empty_aabb()
{
    const Real big = Real(3.402823466e38);
    return AABB3{Vec3(big), Vec3(-big)};
}

void AABB3::grow_to_include(const Vec3& p)
{
    min = Vec3(min.x < p.x ? min.x : p.x, min.y < p.y ? min.y : p.y, min.z < p.z ? min.z : p.z);
    max = Vec3(max.x > p.x ? max.x : p.x, max.y > p.y ? max.y : p.y, max.z > p.z ? max.z : p.z);
}

void AABB3::grow_to_include(const AABB3& b)
{
    grow_to_include(b.min);
    grow_to_include(b.max);
}

void AABB3::thicken(Real t)
{
    min -= Vec3(t);
    max += Vec3(t);
}

bool AABB3::intersects(const AABB3& b) const
{
    for (int i = 0; i < 3; ++i)
        if (b.max[i] < min[i] || b.min[i] > max[i]) return false;
    return true;
}

bool AABB3::contains(const Vec3& p) const
{
    for (int i = 0; i < 3; ++i)
        if (p[i] < min[i] || p[i] > max[i]) return false;
    return true;
}

Vec3 Matrix33::operator*(const Vec3& v) const
{
    return Vec3(m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z, m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
                m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z);
}

Matrix33 Matrix33::operator*(const Matrix33& o) const
{
    Matrix33 r;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) r.m[i][j] = m[i][0] * o.m[0][j] + m[i][1] * o.m[1][j] + m[i][2] * o.m[2][j];
    return r;
}

Matrix33 Matrix33::transposed() const
{
    Matrix33 r;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) r.m[i][j] = m[j][i];
    return r;
}

Real Matrix33::determinant() const
{
    return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
         + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
}

Matrix33 Matrix33::inverse() const
{
    const Real det = determinant();
    const Real inv = det != Real(0) ? Real(1) / det : Real(0);
    Matrix33 r;
    r.m[0][0] = (m[1][1] * m[2][2] - m[1][2] * m[2][1]) * inv;
    r.m[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * inv;
    r.m[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * inv;
    r.m[1][0] = (m[1][2] * m[2][0] - m[1][0] * m[2][2]) * inv;
    r.m[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * inv;
    r.m[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * inv;
    r.m[2][0] = (m[1][0] * m[2][1] - m[1][1] * m[2][0]) * inv;
    r.m[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * inv;
    r.m[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * inv;
    return r;
}

}  // namespace cloth
}  // namespace ages
