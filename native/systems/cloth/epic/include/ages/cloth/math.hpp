// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/PBDSoftsEvolutionFwd.h (FSolverReal, FSolverVec3,
//   FSolverRotation3, FSolverRigidTransform3, FSolverAABB3), Engine/Source/Runtime/Experimental/ChaosCore/Public/Chaos/
//   Vector.h, Rotation.h, Transform.h, AABB.h, Matrix.h (the float instantiations the soft-body solver uses)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// cloth internal contract (lead-owned; tracks change it only through the lead).
// The single-precision maths every cloth port file uses in place of Chaos's
// Softs::FSolverVec3 / FSolverRotation3 / FSolverRigidTransform3 / FSolverAABB3.
// The soft-body solver is float throughout (FSolverReal = FRealSingle in 5.9), so
// cloth does not link the double-precision physcore maths (DESIGN section 3).
// Semantics kept from UE, because ported code relies on them:
//   - Rotation3 a * b rotates by b first, then by a (FQuat).
//   - RigidTransform3 a * b applies a first, then b (FTransform: child * parent).
//   - get_safe_normal returns zero below the tolerance (FVector::GetSafeNormal).
//   - Rotation3::slerp, get_angle and get_rotation_axis follow FQuat (shortest arc).
// Values are in the library's internal scale (centimetres, DESIGN section 8) and the
// host's axes; nothing here assumes an up axis. Trig comes from ages::dmath.
// Track A owns the out-of-line implementations in epic/core/math.cpp.
#ifndef AGES_CLOTH_MATH_HPP
#define AGES_CLOTH_MATH_HPP

#include <stdint.h>

#include "ages/ages_abi.h"

namespace ages {
namespace cloth {

using Real = float;  // Softs::FSolverReal

constexpr Real kSmallNumber = 1.e-8f;      // SMALL_NUMBER
constexpr Real kKindaSmallNumber = 1.e-4f; // KINDA_SMALL_NUMBER
constexpr Real kPi = 3.1415926535897932f;
constexpr int32_t kIndexNone = -1;         // INDEX_NONE

struct Vec2 {
    Real x, y;
};

struct Vec3 {
    Real x, y, z;
    Vec3() : x(0), y(0), z(0) {}
    constexpr Vec3(Real ax, Real ay, Real az) : x(ax), y(ay), z(az) {}
    explicit constexpr Vec3(Real s) : x(s), y(s), z(s) {}
    Real& operator[](int i) { return (&x)[i]; }   // AGES-AXIS-OK: component index, not an axis assumption
    Real operator[](int i) const { return (&x)[i]; }
    Vec3 operator+(const Vec3& o) const { return Vec3(x + o.x, y + o.y, z + o.z); }
    Vec3 operator-(const Vec3& o) const { return Vec3(x - o.x, y - o.y, z - o.z); }
    Vec3 operator-() const { return Vec3(-x, -y, -z); }
    Vec3 operator*(Real s) const { return Vec3(x * s, y * s, z * s); }
    Vec3 operator*(const Vec3& o) const { return Vec3(x * o.x, y * o.y, z * o.z); }  // component-wise (TVector)
    Vec3 operator/(Real s) const { return Vec3(x / s, y / s, z / s); }
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    Vec3& operator*=(Real s) { x *= s; y *= s; z *= s; return *this; }
    Real size_squared() const { return x * x + y * y + z * z; }
    // Inline: the solver's inner loops call these (sqrt is the IEEE instruction, as in ages::dmath::sqrt).
    Real size() const { return __builtin_sqrtf(size_squared()); }
    Vec3 get_safe_normal(Real tolerance = kSmallNumber) const  // zero below tolerance
    {
        const Real square_sum = size_squared();
        if (square_sum == Real(1)) return *this;
        if (square_sum < tolerance) return Vec3(0);
        return *this * (Real(1) / __builtin_sqrtf(square_sum));
    }
    Vec3 get_unsafe_normal() const { return *this * (Real(1) / __builtin_sqrtf(size_squared())); }
    Real safe_normalize(Real epsilon = kSmallNumber)           // returns the old length; 5.9 SafeNormalize
    {
        const Real square_sum = size_squared();
        if (square_sum < epsilon) {
            *this = Vec3(1, 0, 0);  // AGES-AXIS-OK: arbitrary unit vector for a zero input (5.9 AxisVector(0))
            return Real(0);
        }
        const Real length = __builtin_sqrtf(square_sum);
        *this = *this / length;
        return length;
    }
    static Real dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
    static Vec3 cross(const Vec3& a, const Vec3& b)
    {
        return Vec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
    }
};
inline Vec3 operator*(Real s, const Vec3& v) { return v * s; }

struct Vec4 {   // tangent with handedness in w (render data only)
    Real x, y, z, w;
};

// Position + inverse mass, packed as 5.9 Softs::FPAndInvM (16 bytes; the solver's hot array).
struct PAndInvM {
    Vec3 p;
    Real inv_m;
};

// Unit quaternion (x, y, z, w), FQuat convention.
struct Rotation3 {
    Real x, y, z, w;
    static Rotation3 identity() { return Rotation3{0, 0, 0, 1}; }
    Rotation3 operator*(const Rotation3& b) const;   // this after b
    Rotation3 inverse() const { return Rotation3{-x, -y, -z, w}; }
    Vec3 rotate_vector(const Vec3& v) const;
    Vec3 unrotate_vector(const Vec3& v) const;
    Real get_angle() const;                          // [0, 2pi)
    Vec3 get_rotation_axis() const;                  // unit; arbitrary axis for identity, as FQuat
    static Rotation3 slerp(const Rotation3& a, const Rotation3& b, Real t);  // FQuat::Slerp (shortest arc, normalized)
    static Rotation3 from_axis_angle(const Vec3& unit_axis, Real radians);
    static Rotation3 from_ages(const ages_quat& q) { return Rotation3{q.x, q.y, q.z, q.w}; }
    ages_quat to_ages() const { return ages_quat{x, y, z, w}; }
};

// Rotation + translation (+ uniform or per-axis scale where 5.9 keeps it), FTransform semantics.
struct RigidTransform3 {
    Rotation3 rotation;
    Vec3 translation;
    Vec3 scale{1, 1, 1};
    static RigidTransform3 identity() { return RigidTransform3{Rotation3::identity(), Vec3(0), Vec3(1)}; }
    Vec3 transform_position(const Vec3& p) const;            // scale, rotate, translate
    Vec3 transform_position_no_scale(const Vec3& p) const;
    Vec3 transform_vector(const Vec3& v) const;
    Vec3 transform_vector_no_scale(const Vec3& v) const;
    Vec3 inverse_transform_position(const Vec3& p) const;
    Vec3 inverse_transform_position_no_scale(const Vec3& p) const;
    Vec3 inverse_transform_vector_no_scale(const Vec3& v) const;
    RigidTransform3 operator*(const RigidTransform3& parent) const;  // this, then parent
    RigidTransform3 inverse() const;
    RigidTransform3 get_relative_transform(const RigidTransform3& other) const;  // this * other^-1
};

struct AABB3 {
    Vec3 min;
    Vec3 max;
    static AABB3 empty_aabb();  // inverted infinite box (TAABB::EmptyAABB)
    void grow_to_include(const Vec3& p);
    void grow_to_include(const AABB3& b);
    void thicken(Real t);
    bool intersects(const AABB3& b) const;
    bool contains(const Vec3& p) const;
    Vec3 center() const { return (min + max) * 0.5f; }
    Vec3 extents() const { return max - min; }
};

// 3x3 used by bending, area and anisotropic constraints (PMatrix<FSolverReal, 3, 3>);
// m[row][col], column vectors, as Chaos's PMatrix maths is written.
struct Matrix33 {
    Real m[3][3];
    Vec3 operator*(const Vec3& v) const;
    Matrix33 operator*(const Matrix33& o) const;
    Matrix33 transposed() const;
    Real determinant() const;
    Matrix33 inverse() const;
};

// Inline: the solver's inner loops call these (same operations as before, now visible to the compiler there).
inline Vec3 Rotation3::rotate_vector(const Vec3& v) const
{
    const Vec3 q(x, y, z);
    const Vec3 t = Vec3::cross(q, v) * Real(2);
    return v + t * w + Vec3::cross(q, t);
}
inline Vec3 Rotation3::unrotate_vector(const Vec3& v) const
{
    const Vec3 q(-x, -y, -z);
    const Vec3 t = Vec3::cross(q, v) * Real(2);
    return v + t * w + Vec3::cross(q, t);
}
inline Vec3 RigidTransform3::transform_position(const Vec3& p) const { return rotation.rotate_vector(scale * p) + translation; }
inline Vec3 RigidTransform3::transform_position_no_scale(const Vec3& p) const { return rotation.rotate_vector(p) + translation; }
inline Vec3 RigidTransform3::transform_vector(const Vec3& v) const { return rotation.rotate_vector(scale * v); }
inline Vec3 RigidTransform3::transform_vector_no_scale(const Vec3& v) const { return rotation.rotate_vector(v); }
inline void AABB3::grow_to_include(const Vec3& p)
{
    min = Vec3(min.x < p.x ? min.x : p.x, min.y < p.y ? min.y : p.y, min.z < p.z ? min.z : p.z);
    max = Vec3(max.x > p.x ? max.x : p.x, max.y > p.y ? max.y : p.y, max.z > p.z ? max.z : p.z);
}

}  // namespace cloth
}  // namespace ages

#endif  // AGES_CLOTH_MATH_HPP
