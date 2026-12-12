// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosCore/Public/Chaos/Real.h, Vector.h, Rotation.h,
//           Transform.h, AABB.h, Matrix.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
//
// ages_physcore internal contract (lead-owned; tracks change it only through the lead).
// The maths types every phys port file uses in place of Chaos's TVec3 / TRotation /
// TRigidTransform / TAABB and UE Core's FVector / FQuat / FTransform. They keep the
// UE semantics the ported code relies on:
//   - Real is double (Chaos FReal); RealSingle is float (FRealSingle).
//   - Rotation3 a * b rotates by b first, then by a (FQuat).
//   - RigidTransform3 a * b applies a first, then b (FTransform: child * parent).
//   - get_safe_normal returns zero below the tolerance (FVector::GetSafeNormal).
// Values are in the library's internal scale (centimetres, DESIGN section 8) and the
// host's axes; nothing here assumes an up axis.
// Track A owns the implementations in epic/core/math/*.cpp; trivial members are inline.
#ifndef AGES_PHYS_MATH_HPP
#define AGES_PHYS_MATH_HPP

#include <stdint.h>

namespace ages {
namespace phys {

using RealDouble = double;
using RealSingle = float;
using Real = RealDouble;

constexpr Real kSmallNumber = Real(1.e-8);      // UE_SMALL_NUMBER
constexpr Real kKindaSmallNumber = Real(1.e-4); // UE_KINDA_SMALL_NUMBER
constexpr Real kPi = Real(3.1415926535897932384626433832795);
constexpr int32_t kIndexNone = -1;               // INDEX_NONE

template <class T>
struct TVec3 {
    T x, y, z;

    constexpr TVec3() : x(0), y(0), z(0) {}
    constexpr TVec3(T in_x, T in_y, T in_z) : x(in_x), y(in_y), z(in_z) {}
    template <class U>
    constexpr explicit TVec3(const TVec3<U>& o) : x(T(o.x)), y(T(o.y)), z(T(o.z)) {}

    T operator[](int32_t i) const { return i == 0 ? x : (i == 1 ? y : z); }
    T& operator[](int32_t i) { return i == 0 ? x : (i == 1 ? y : z); }

    TVec3 operator+(const TVec3& o) const { return TVec3(x + o.x, y + o.y, z + o.z); }
    TVec3 operator-(const TVec3& o) const { return TVec3(x - o.x, y - o.y, z - o.z); }
    TVec3 operator-() const { return TVec3(-x, -y, -z); }
    TVec3 operator*(T s) const { return TVec3(x * s, y * s, z * s); }
    TVec3 operator/(T s) const { return TVec3(x / s, y / s, z / s); }
    TVec3 operator*(const TVec3& o) const { return TVec3(x * o.x, y * o.y, z * o.z); }  // component-wise
    TVec3& operator+=(const TVec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    TVec3& operator-=(const TVec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    TVec3& operator*=(T s) { x *= s; y *= s; z *= s; return *this; }

    static TVec3 zero() { return TVec3(); }
    static T dot(const TVec3& a, const TVec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
    static TVec3 cross(const TVec3& a, const TVec3& b)
    {
        return TVec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
    }
    T size_squared() const { return dot(*this, *this); }
    T size() const;                                                  // math.cpp (deterministic sqrt)
    TVec3 get_safe_normal(T tolerance = T(kSmallNumber)) const;      // zero when size_squared <= tolerance
    TVec3 get_orthogonal_vector() const;                             // TVec3::GetOrthogonalVector
    T max_abs() const;
};
using Vec3 = TVec3<Real>;
using Vec3f = TVec3<RealSingle>;

// Unit quaternion (x, y, z, w), the FQuat convention.
template <class T>
struct TRotation3 {
    T x, y, z, w;

    constexpr TRotation3() : x(0), y(0), z(0), w(1) {}
    constexpr TRotation3(T in_x, T in_y, T in_z, T in_w) : x(in_x), y(in_y), z(in_z), w(in_w) {}

    static TRotation3 identity() { return TRotation3(); }
    static TRotation3 from_axis_angle(const TVec3<T>& unit_axis, T radians);   // math.cpp
    static TRotation3 from_rotated_vector(const TVec3<T>& rotation_vector);    // exp map (FRotation3::FromRotatedVector)
    static TRotation3 integrate_rotation_with_angular_velocity(const TRotation3& r, const TVec3<T>& w, T dt);
    TRotation3 inverse() const { return TRotation3(-x, -y, -z, w); }
    TVec3<T> rotate_vector(const TVec3<T>& v) const;          // math.cpp
    TVec3<T> unrotate_vector(const TVec3<T>& v) const;        // math.cpp
    TRotation3 get_normalized() const;                        // math.cpp
    T size_squared() const { return x * x + y * y + z * z + w * w; }
};
using Rotation3 = TRotation3<Real>;
using Rotation3f = TRotation3<RealSingle>;

// FQuat::operator*: (a * b).rotate_vector(v) == a.rotate_vector(b.rotate_vector(v)).
template <class T>
inline TRotation3<T> operator*(const TRotation3<T>& a, const TRotation3<T>& b)
{
    return TRotation3<T>(a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
                         a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                         a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
                         a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z);
}

// FRigidTransform3 / FTransform without the SIMD layout. Scale is per axis.
struct RigidTransform3 {
    Rotation3 rotation;
    Vec3 translation;
    Vec3 scale{1, 1, 1};

    static RigidTransform3 identity() { return RigidTransform3(); }
    Vec3 transform_position(const Vec3& p) const;             // R(S p) + T
    Vec3 transform_position_no_scale(const Vec3& p) const;    // R p + T
    Vec3 transform_vector(const Vec3& v) const;
    Vec3 transform_vector_no_scale(const Vec3& v) const;
    Vec3 inverse_transform_position(const Vec3& p) const;
    Vec3 inverse_transform_position_no_scale(const Vec3& p) const;
    Vec3 inverse_transform_vector_no_scale(const Vec3& v) const;
    RigidTransform3 inverse() const;
    // FTransform::GetRelativeTransform: this relative to other.
    RigidTransform3 get_relative_transform(const RigidTransform3& other) const;
};
// FTransform::operator*: a is applied first, then b (child * parent = child in parent's space).
RigidTransform3 operator*(const RigidTransform3& a, const RigidTransform3& b);

// FMatrix33-style 3x3 with UE's storage (m[row][col], vectors as rows in UE's PMatrix).
struct Matrix33 {
    Real m[3][3];
    static Matrix33 identity();
    static Matrix33 diagonal(const Vec3& d);
};

template <class T>
struct TAABB3 {
    TVec3<T> min;
    TVec3<T> max;

    static TAABB3 empty_aabb();                    // min = +huge, max = -huge (TAABB::EmptyAABB)
    static TAABB3 full_aabb();
    bool is_empty() const { return min.x > max.x || min.y > max.y || min.z > max.z; }
    void grow_to_include(const TVec3<T>& p);
    void grow_to_include(const TAABB3& b);
    void thicken(T thickness);
    void thicken_symmetrically(const TVec3<T>& v);
    bool intersects(const TAABB3& o) const
    {
        return !(o.min.x > max.x || min.x > o.max.x || o.min.y > max.y || min.y > o.max.y ||
                 o.min.z > max.z || min.z > o.max.z);
    }
    bool contains(const TVec3<T>& p) const;
    TVec3<T> center() const { return (min + max) * T(0.5); }
    TVec3<T> extents() const { return max - min; }
    TAABB3 transformed_aabb(const RigidTransform3& tm) const;
    // Ray slab test (TAABB::RaycastFast); inv_dir components may be +/-inf.
    bool raycast_fast(const TVec3<T>& start, const TVec3<T>& dir, const TVec3<T>& inv_dir,
                      const bool* parallel, T length, T inv_length, T& out_time, TVec3<T>& out_position) const;
};
using AABB3 = TAABB3<Real>;
using AABB3f = TAABB3<RealSingle>;

}  // namespace phys
}  // namespace ages

#endif  // AGES_PHYS_MATH_HPP
