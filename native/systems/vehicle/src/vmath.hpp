// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// vmath.hpp - small deterministic maths on ages_vec3 / ages_quat for the vehicle
// system (docs/systems/vehicle/tracks/A-core.md). Our own code, written from the
// maths. Trig and sqrt go through ages::dmath; no <cmath> transcendentals.
#ifndef AGES_VEHICLE_VMATH_HPP
#define AGES_VEHICLE_VMATH_HPP

#include <cstdint>

#include "ages/core/dmath.hpp"
#include "src/vehicle_sim.hpp"

namespace ages {
namespace vehicle {

constexpr float kPi = ::ages::dmath::kPi;
constexpr float kTwoPi = ::ages::dmath::kTwoPi;
constexpr float kHalfPi = 1.57079632679489661923f;
constexpr float kSmallNumber = 1e-8f;
constexpr float kKindaSmallNumber = 1e-4f;
constexpr float kMaxFloat = 3.402823466e+38f;

/* ---- scalars -------------------------------------------------------------- */
inline float abs(float x) { return __builtin_fabsf(x); }
inline int32_t abs(int32_t x) { return x < 0 ? -x : x; }
inline float min(float a, float b) { return a < b ? a : b; }
inline float max(float a, float b) { return a > b ? a : b; }
inline int32_t min(int32_t a, int32_t b) { return a < b ? a : b; }
inline int32_t max(int32_t a, int32_t b) { return a > b ? a : b; }
inline float clamp(float x, float lo, float hi) { return x < lo ? lo : (x < hi ? x : hi); }
inline int32_t clamp(int32_t x, int32_t lo, int32_t hi) { return x < lo ? lo : (x < hi ? x : hi); }
inline float lerp(float a, float b, float t) { return a + t * (b - a); }
// -1, 0 or +1.
inline float sign(float x) { return x > 0.0f ? 1.0f : (x < 0.0f ? -1.0f : 0.0f); }
inline float deg(float radians) { return radians * (180.0f / kPi); }
inline float rad(float degrees) { return degrees * (kPi / 180.0f); }
inline bool is_finite(float x) { return __builtin_isfinite(x) != 0; }
inline float sqrt(float x) { return ::ages::dmath::sqrt(x); }

// Fractional part (same sign as x); *integer_part gets x rounded toward zero.
inline float modf(float x, float* integer_part)
{
    const float whole = __builtin_truncf(x);
    *integer_part = whole;
    return x - whole;
}

/* ---- trigonometry --------------------------------------------------------- */
inline float sin(float radians) { return ::ages::dmath::sin(radians); }
inline float cos(float radians) { return ::ages::dmath::cos(radians); }
inline float atan2(float y, float x) { return ::ages::dmath::atan2(y, x); }
inline float atan(float x) { return ::ages::dmath::atan2(x, 1.0f); }

// asin and acos clamp their input to [-1, 1].
inline float asin(float x)
{
    const float c = clamp(x, -1.0f, 1.0f);
    return ::ages::dmath::atan2(c, ::ages::dmath::sqrt((1.0f - c) * (1.0f + c)));
}
inline float acos(float x)
{
    const float c = clamp(x, -1.0f, 1.0f);
    return ::ages::dmath::atan2(::ages::dmath::sqrt((1.0f - c) * (1.0f + c)), c);
}

// e^x: range reduction by ln 2 (split in two parts so n * hi is exact), a
// degree-7 Taylor polynomial on [-ln2/2, ln2/2], then a power of two built
// from the exponent bits. Overflows to +inf, underflows to 0, keeps NaN.
inline float exp(float x)
{
    if (x != x) return x;
    if (x > 88.72283f) return __builtin_inff();
    if (x < -103.97208f) return 0.0f;

    const float scaled = x * 1.44269504088896341f; // 1 / ln 2
    const int32_t n = static_cast<int32_t>(scaled + (scaled >= 0.0f ? 0.5f : -0.5f));
    const float fn = static_cast<float>(n);
    const float r = (x - fn * 0.693359375f) - fn * -2.12194440e-4f;

    float p = 1.0f / 5040.0f;
    p = p * r + 1.0f / 720.0f;
    p = p * r + 1.0f / 120.0f;
    p = p * r + 1.0f / 24.0f;
    p = p * r + 1.0f / 6.0f;
    p = p * r + 0.5f;
    const float poly = 1.0f + (r + (r * r) * p);

    // 2^n in two steps, so results near the ends of the range stay correct.
    auto pow2 = [](int32_t e) {
        const uint32_t bits = static_cast<uint32_t>(e + 127) << 23;
        float f;
        __builtin_memcpy(&f, &bits, sizeof f);
        return f;
    };
    const int32_t half = n / 2;
    return poly * pow2(half) * pow2(n - half);
}

/* ---- vectors -------------------------------------------------------------- */
inline ages_vec3 vec3(float x, float y, float z) { return ages_vec3{x, y, z}; }
inline ages_vec3 zero_vector() { return ages_vec3{0.0f, 0.0f, 0.0f}; }
inline ages_vec3 operator+(ages_vec3 a, ages_vec3 b) { return ::ages::dmath::add(a, b); }
inline ages_vec3 operator-(ages_vec3 a, ages_vec3 b) { return ::ages::dmath::sub(a, b); }
inline ages_vec3 operator-(ages_vec3 a) { return vec3(-a.x, -a.y, -a.z); }
inline ages_vec3 operator*(ages_vec3 a, float s) { return ::ages::dmath::scale(a, s); }
inline ages_vec3 operator*(float s, ages_vec3 a) { return ::ages::dmath::scale(a, s); }
inline ages_vec3 operator/(ages_vec3 a, float s) { return ::ages::dmath::scale(a, 1.0f / s); }
inline ages_vec3& operator+=(ages_vec3& a, ages_vec3 b) { a = a + b; return a; }
inline ages_vec3& operator-=(ages_vec3& a, ages_vec3 b) { a = a - b; return a; }
inline ages_vec3& operator*=(ages_vec3& a, float s) { a = a * s; return a; }

inline float dot(ages_vec3 a, ages_vec3 b) { return ::ages::dmath::dot(a, b); }
inline ages_vec3 cross(ages_vec3 a, ages_vec3 b) { return ::ages::dmath::cross(a, b); }
inline float size_squared(ages_vec3 v) { return dot(v, v); }
inline float size(ages_vec3 v) { return ::ages::dmath::sqrt(dot(v, v)); }
inline float size_2d(ages_vec3 v) { return ::ages::dmath::sqrt(v.x * v.x + v.y * v.y); }
inline bool is_nearly_zero(ages_vec3 v, float tolerance = kKindaSmallNumber)
{
    return abs(v.x) <= tolerance && abs(v.y) <= tolerance && abs(v.z) <= tolerance;
}
// Unit vector, or `fallback` when the squared length is below `tolerance`.
inline ages_vec3 get_safe_normal(ages_vec3 v, float tolerance = kSmallNumber,
                                 ages_vec3 fallback = ages_vec3{0.0f, 0.0f, 0.0f})
{
    const float square = size_squared(v);
    if (square == 1.0f) return v;
    if (square < tolerance) return fallback;
    return v * (1.0f / ::ages::dmath::sqrt(square));
}
// Normalises in place; leaves v unchanged (returns false) below `tolerance`.
inline bool normalize(ages_vec3& v, float tolerance = kSmallNumber)
{
    const float square = size_squared(v);
    if (!(square > tolerance)) return false;
    v = v * (1.0f / ::ages::dmath::sqrt(square));
    return true;
}

/* ---- quaternions ---------------------------------------------------------- */
inline ages_quat quat_identity() { return ::ages::dmath::quat_identity(); }
inline ages_quat quat_mul(ages_quat a, ages_quat b) { return ::ages::dmath::quat_mul(a, b); }
inline ages_quat quat_inverse(ages_quat q) { return ::ages::dmath::quat_conjugate(q); } // unit q
inline ages_quat quat_normalize(ages_quat q)
{
    const float square = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (!(square >= kSmallNumber)) return quat_identity();
    const float s = 1.0f / ::ages::dmath::sqrt(square);
    return ages_quat{q.x * s, q.y * s, q.z * s, q.w * s};
}
inline ages_vec3 quat_rotate(ages_quat q, ages_vec3 v) { return ::ages::dmath::quat_rotate(q, v); }
inline ages_vec3 quat_unrotate(ages_quat q, ages_vec3 v)
{
    return ::ages::dmath::quat_rotate(::ages::dmath::quat_conjugate(q), v);
}
// `axis` must be unit length.
inline ages_quat quat_from_axis_angle(ages_vec3 axis, float radians)
{
    return ::ages::dmath::quat_axis_angle(axis, radians);
}
// Angle in [0, 2*pi]; the axis is +X when there is no rotation.
inline void quat_to_axis_angle(ages_quat q, ages_vec3* out_axis, float* out_radians)
{
    const ages_vec3 v = vec3(q.x, q.y, q.z);
    const float s = size(v);
    *out_radians = 2.0f * ::ages::dmath::atan2(s, q.w);
    *out_axis = s > 1e-6f ? v * (1.0f / s) : vec3(1.0f, 0.0f, 0.0f);
}
// Shortest rotation taking unit vector a onto unit vector b. For opposite
// vectors it turns pi about an axis orthogonal to a.
inline ages_quat quat_find_between_normals(ages_vec3 a, ages_vec3 b)
{
    const float w = 1.0f + dot(a, b);
    if (w >= 1e-6f) {
        const ages_vec3 c = cross(a, b);
        return quat_normalize(ages_quat{c.x, c.y, c.z, w});
    }
    const ages_vec3 axis = abs(a.x) > abs(a.z) ? vec3(-a.y, a.x, 0.0f) : vec3(0.0f, -a.z, a.y);
    return quat_normalize(ages_quat{axis.x, axis.y, axis.z, 0.0f});
}

/* ---- poses (rotation then translation, no scale) -------------------------- */
inline SimPose pose_identity() { return SimPose{quat_identity(), zero_vector()}; }
inline ages_vec3 pose_transform_vector(const SimPose& t, ages_vec3 v) { return quat_rotate(t.rot, v); }
inline ages_vec3 pose_transform_position(const SimPose& t, ages_vec3 p)
{
    return quat_rotate(t.rot, p) + t.pos;
}
inline ages_vec3 pose_inverse_transform_vector(const SimPose& t, ages_vec3 v) { return quat_unrotate(t.rot, v); }
inline ages_vec3 pose_inverse_transform_position(const SimPose& t, ages_vec3 p)
{
    return quat_unrotate(t.rot, p - t.pos);
}

/* ---- fixed-capacity array ------------------------------------------------- */
// A plain array of N elements with a count: no allocation. Add() past capacity
// is refused and counted (Dropped()).
template <typename T, int32_t N>
struct FixedArray {
    T Data[N] = {};
    int32_t Count = 0;
    int32_t DroppedCount = 0;

    static constexpr int32_t Capacity() { return N; }
    int32_t Num() const { return Count; }
    int32_t Dropped() const { return DroppedCount; }
    bool IsEmpty() const { return Count == 0; }
    void Empty() { Count = 0; DroppedCount = 0; }
    bool Add(const T& value)
    {
        if (Count >= N) { ++DroppedCount; return false; }
        Data[Count++] = value;
        return true;
    }
    T& operator[](int32_t i) { return Data[i]; }
    const T& operator[](int32_t i) const { return Data[i]; }
    T* begin() { return Data; }
    T* end() { return Data + Count; }
    const T* begin() const { return Data; }
    const T* end() const { return Data + Count; }
};

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_VMATH_HPP
