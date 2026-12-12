// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Scalar and vector maths shared by the animation libraries, on top of
// ages/core/dmath.hpp (deterministic sin/cos/atan2/sqrt). Everything here is
// deterministic: no libm transcendental is called.
#ifndef AGES_ANIMCORE_MATH_HPP
#define AGES_ANIMCORE_MATH_HPP

#include <stdint.h>

#include "ages/ages_anim_types.h"
#include "ages/core/dmath.hpp"

namespace ages {
namespace anim {

constexpr float kPi = dmath::kPi;
constexpr float kTwoPi = dmath::kTwoPi;
constexpr float kSmall = 1e-8f;

inline float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
inline float saturate(float x) { return clampf(x, 0.0f, 1.0f); }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline float absf(float x) { return __builtin_fabsf(x); }
inline float minf(float a, float b) { return a < b ? a : b; }
inline float maxf(float a, float b) { return a > b ? a : b; }
inline bool finitef(float x) { return __builtin_isfinite(x) != 0; }
inline float deg_to_rad(float degrees) { return degrees * (kPi / 180.0f); }

float det_exp(float x);              // e^x
float det_log(float x);              // natural log; x <= 0 gives -infinity
float det_pow(float x, float y);     // x >= 0
float det_asin(float x);             // input clamped to [-1, 1]
float det_acos(float x);             // input clamped to [-1, 1]
float wrap_angle(float radians);     // into (-pi, pi]

// AGES_EASE_* applied to t clamped to [0, 1]; unknown kinds are linear.
float ease(int32_t kind, float t);

// Operators for the ABI vector types. `using namespace ages::anim;` brings them in.
// Quaternion product matches dmath::quat_mul: a * b rotates by b, then by a.
// quat * vector rotates the vector (unit quaternion).
namespace ops {

inline ages_vec3 operator+(ages_vec3 a, ages_vec3 b) { return dmath::add(a, b); }
inline ages_vec3 operator-(ages_vec3 a, ages_vec3 b) { return dmath::sub(a, b); }
inline ages_vec3 operator-(ages_vec3 a) { return ages_vec3{-a.x, -a.y, -a.z}; }
inline ages_vec3 operator*(ages_vec3 a, float s) { return dmath::scale(a, s); }
inline ages_vec3 operator*(float s, ages_vec3 a) { return dmath::scale(a, s); }
inline ages_vec3 operator*(ages_vec3 a, ages_vec3 b) { return dmath::mul(a, b); }
inline ages_vec3 operator/(ages_vec3 a, float s) { return dmath::scale(a, 1.0f / s); }
inline ages_vec3& operator+=(ages_vec3& a, ages_vec3 b) { return a = dmath::add(a, b); }
inline ages_vec3& operator-=(ages_vec3& a, ages_vec3 b) { return a = dmath::sub(a, b); }
inline ages_vec3& operator*=(ages_vec3& a, float s) { return a = dmath::scale(a, s); }
inline ages_quat operator*(ages_quat a, ages_quat b) { return dmath::quat_mul(a, b); }
inline ages_vec3 operator*(ages_quat q, ages_vec3 v) { return dmath::quat_rotate(q, v); }

}  // namespace ops
using namespace ops;

}  // namespace anim
}  // namespace ages

#endif
