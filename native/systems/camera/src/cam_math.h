// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Deterministic maths the camera needs beyond ages::dmath. Same rules: own
// series (libm differs between platforms), no fast-math.
#ifndef AGES_CAMERA_MATH_H
#define AGES_CAMERA_MATH_H

#include "ages/core/dmath.hpp"

namespace ages {
namespace camera {

constexpr float kDegToRad = dmath::kPi / 180.0f;

inline float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
inline float absf(float x) { return x < 0.0f ? -x : x; }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }

float dexp(float x);          // e^x
float dlog(float x);          // natural log; x > 0
float dpow2(float x);         // 2^x
float dasin(float x);         // x clamped to [-1, 1]
float dacos(float x);         // x clamped to [-1, 1]
float datan(float x);
float wrap_pi(float radians); // to (-pi, pi]

}  // namespace camera
}  // namespace ages

#endif
