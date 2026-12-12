// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/RigVM/Source/RigVM/Private/RigVMFunctions/Math/RigVMFunction_MathBool.cpp,
//           RigVMFunction_MathFloat.cpp, RigVMFunction_MathInt.cpp, RigVMFunction_MathVector.cpp,
//           RigVMFunction_MathQuaternion.cpp, RigVMFunction_MathTransform.cpp, RigVMMathLibrary.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Differences from the source: floats instead of doubles; integer arithmetic
// wraps instead of overflowing; inputs outside a function's domain give 0 where
// the source would give NaN; Wrap does not loop; From Two Vectors uses
// animcore's shortest rotation (the axis for opposite vectors may differ).
// Not ported yet: array variants, Euler and rotator nodes, matrix, colour, box,
// ray and plane nodes, mirror, spatial clamp, Bezier, RBF, flip-flop and once.

#include "ages/animcore/transform.hpp"
#include "ages/rigvm/vm.hpp"

namespace ages {
namespace rigvm {
namespace {

using namespace ages::anim;

constexpr float kTiny = 1e-8f;
constexpr float kParallel = 0.999845f;
constexpr float kOrthogonal = 0.017455f;

float F(const Node& n, uint32_t pin) { return n.get<float>(pin); }
int32_t I(const Node& n, uint32_t pin) { return n.get<int32_t>(pin); }
uint32_t U(const Node& n, uint32_t pin) { return n.get<uint32_t>(pin); }
bool B(const Node& n, uint32_t pin) { return n.get<uint32_t>(pin) != 0; }
ages_vec3 V(const Node& n, uint32_t pin) { return n.get<ages_vec3>(pin); }
ages_quat Q(const Node& n, uint32_t pin) { return n.get<ages_quat>(pin); }
Transform T(const Node& n, uint32_t pin) { return Transform::from(n.get<ages_transform>(pin)); }

void out_f(const Node& n, uint32_t pin, float v) { n.set<float>(pin, v); }
void out_i(const Node& n, uint32_t pin, uint32_t v) { n.set<uint32_t>(pin, v); }
void out_b(const Node& n, uint32_t pin, bool v) { n.set<uint32_t>(pin, v ? 1u : 0u); }
void out_v(const Node& n, uint32_t pin, ages_vec3 v) { n.set<ages_vec3>(pin, v); }
void out_q(const Node& n, uint32_t pin, ages_quat v) { n.set<ages_quat>(pin, v); }
void out_t(const Node& n, uint32_t pin, const Transform& v) { n.set<ages_transform>(pin, v.to_ages()); }

bool nearly_zero(float x, float tolerance = kTiny) { return absf(x) <= tolerance; }
bool nearly_zero(ages_vec3 v, float tolerance = 1e-4f)
{
    return absf(v.x) <= tolerance && absf(v.y) <= tolerance && absf(v.z) <= tolerance;
}
float safe_div(float a, float b) { return nearly_zero(b) ? 0.0f : a / b; }
float safe_mod(float a, float b) { return (nearly_zero(b) || b < 0.0f) ? 0.0f : __builtin_fmodf(a, b); }
float round_half_up(float x) { return __builtin_floorf(x + 0.5f); }
int32_t to_int(float x)
{
    if (!(x == x)) return 0;
    return static_cast<int32_t>(clampf(x, -2147483648.0f, 2147483520.0f));
}
float wrap(float x, float lo, float hi)
{
    const float size = hi - lo;
    if (!(size > 0.0f)) return hi;
    if (x < lo) x += __builtin_ceilf((lo - x) / size) * size;
    if (x > hi) x -= __builtin_ceilf((x - hi) / size) * size;
    return x;
}
float power(float a, float b)
{
    if (a >= 0.0f) return det_pow(a, b);
    if (__builtin_floorf(b) != b) return 0.0f;
    const float r = det_pow(-a, b);
    return __builtin_fmodf(b, 2.0f) != 0.0f ? -r : r;
}
float remap(float x, float src_lo, float src_hi, float dst_lo, float dst_hi, bool clamp)
{
    float ratio = 0.0f;
    if (!nearly_zero(src_lo - src_hi)) ratio = (x - src_lo) / (src_hi - src_lo);
    if (clamp) ratio = saturate(ratio);
    return lerpf(dst_lo, dst_hi, ratio);
}

#define FN(name, ...) \
    void name(const Node& n) { __VA_ARGS__; }

/* ---- bool: inputs then outputs ---------------------------------------------- */
FN(bool_not, out_b(n, 1, !B(n, 0)))
FN(bool_and, out_b(n, 2, B(n, 0) && B(n, 1)))
FN(bool_nand, out_b(n, 2, !B(n, 0) && !B(n, 1)))  // as the source: neither input
FN(bool_nand2, out_b(n, 2, !(B(n, 0) && B(n, 1))))
FN(bool_or, out_b(n, 2, B(n, 0) || B(n, 1)))
FN(bool_eq, out_b(n, 2, B(n, 0) == B(n, 1)))
FN(bool_ne, out_b(n, 2, B(n, 0) != B(n, 1)))
FN(bool_to_float, out_f(n, 1, B(n, 0) ? 1.0f : 0.0f))
FN(bool_to_int, out_i(n, 1, B(n, 0) ? 1u : 0u))

struct ToggleState {
    uint32_t initialized;
    uint32_t last;
};
void bool_toggled(const Node& n)
{
    ToggleState* s = reinterpret_cast<ToggleState*>(n.state());
    const uint32_t value = B(n, 0) ? 1u : 0u;
    out_b(n, 1, s->initialized && s->last != value);
    s->initialized = 1;
    s->last = value;
}

/* ---- float ------------------------------------------------------------------- */
FN(f_add, out_f(n, 2, F(n, 0) + F(n, 1)))
FN(f_sub, out_f(n, 2, F(n, 0) - F(n, 1)))
FN(f_mul, out_f(n, 2, F(n, 0) * F(n, 1)))
FN(f_div, out_f(n, 2, safe_div(F(n, 0), F(n, 1))))
FN(f_mod, out_f(n, 2, safe_mod(F(n, 0), F(n, 1))))
FN(f_min, out_f(n, 2, minf(F(n, 0), F(n, 1))))
FN(f_max, out_f(n, 2, maxf(F(n, 0), F(n, 1))))
FN(f_pow, out_f(n, 2, power(F(n, 0), F(n, 1))))
FN(f_sqrt, out_f(n, 1, F(n, 0) < 0.0f ? 0.0f : dmath::sqrt(F(n, 0))))
FN(f_neg, out_f(n, 1, -F(n, 0)))
FN(f_abs, out_f(n, 1, absf(F(n, 0))))
FN(f_one_minus, out_f(n, 1, 1.0f - F(n, 0)))
FN(f_floor, const float r = __builtin_floorf(F(n, 0)); out_f(n, 1, r); n.set<int32_t>(2, to_int(r)))
FN(f_ceil, const float r = __builtin_ceilf(F(n, 0)); out_f(n, 1, r); n.set<int32_t>(2, to_int(r)))
FN(f_round, const float r = round_half_up(F(n, 0)); out_f(n, 1, r); n.set<int32_t>(2, to_int(r)))
FN(f_to_int, n.set<int32_t>(1, to_int(__builtin_floorf(F(n, 0)))))
FN(f_sign, out_f(n, 1, F(n, 0) < 0.0f ? -1.0f : 1.0f))
FN(f_clamp, out_f(n, 3, clampf(F(n, 0), F(n, 1), F(n, 2))))
FN(f_wrap, out_f(n, 3, wrap(F(n, 0), F(n, 1), F(n, 2))))
FN(f_lerp, out_f(n, 3, lerpf(F(n, 0), F(n, 1), F(n, 2))))
FN(f_remap, out_f(n, 6, remap(F(n, 0), F(n, 1), F(n, 2), F(n, 3), F(n, 4), B(n, 5))))
FN(f_eq, out_b(n, 2, F(n, 0) == F(n, 1)))
FN(f_ne, out_b(n, 2, F(n, 0) != F(n, 1)))
FN(f_gt, out_b(n, 2, F(n, 0) > F(n, 1)))
FN(f_lt, out_b(n, 2, F(n, 0) < F(n, 1)))
FN(f_ge, out_b(n, 2, F(n, 0) >= F(n, 1)))
FN(f_le, out_b(n, 2, F(n, 0) <= F(n, 1)))
FN(f_nearly_zero, out_b(n, 2, nearly_zero(F(n, 0), maxf(F(n, 1), kTiny))))
FN(f_nearly_equal, out_b(n, 3, nearly_zero(F(n, 0) - F(n, 1), maxf(F(n, 2), kTiny))))
FN(f_deg, out_f(n, 1, F(n, 0) * (180.0f / kPi)))
FN(f_rad, out_f(n, 1, deg_to_rad(F(n, 0))))
FN(f_sin, out_f(n, 1, dmath::sin(F(n, 0))))
FN(f_cos, out_f(n, 1, dmath::cos(F(n, 0))))
FN(f_tan, float s; float c; dmath::sincos(F(n, 0), &s, &c); out_f(n, 1, safe_div(s, c)))
FN(f_asin, out_f(n, 1, absf(F(n, 0)) > 1.0f ? 0.0f : det_asin(F(n, 0))))
FN(f_acos, out_f(n, 1, absf(F(n, 0)) > 1.0f ? 0.0f : det_acos(F(n, 0))))
FN(f_atan, out_f(n, 1, dmath::atan2(F(n, 0), 1.0f)))
FN(f_atan2, out_f(n, 2, dmath::atan2(F(n, 0), F(n, 1))))
FN(f_exp, out_f(n, 1, det_exp(F(n, 0))))

// operands: a, b, c, alpha, beta, gamma, valid
void f_law_of_cosine(const Node& n)
{
    const float a = F(n, 0), b = F(n, 1), c = F(n, 2);
    if (a <= 0.0f || b <= 0.0f || c <= 0.0f || a + b < c || a + c < b || b + c < a) {
        out_f(n, 3, 0.0f);
        out_f(n, 4, 0.0f);
        out_f(n, 5, 0.0f);
        out_b(n, 6, false);
        return;
    }
    const float gamma = det_acos((a * a + b * b - c * c) / (2.0f * a * b));
    const float beta = det_acos((a * a + c * c - b * b) / (2.0f * a * c));
    out_f(n, 3, kPi - gamma - beta);
    out_f(n, 4, beta);
    out_f(n, 5, gamma);
    out_b(n, 6, true);
}

/* ---- int --------------------------------------------------------------------- */
FN(i_add, out_i(n, 2, U(n, 0) + U(n, 1)))
FN(i_sub, out_i(n, 2, U(n, 0) - U(n, 1)))
FN(i_mul, out_i(n, 2, U(n, 0) * U(n, 1)))
void i_div(const Node& n)
{
    const int32_t b = I(n, 1);
    if (b == 0) out_i(n, 2, 0u);
    else if (b == -1) out_i(n, 2, 0u - U(n, 0));
    else n.set<int32_t>(2, I(n, 0) / b);
}
void i_mod(const Node& n)
{
    const int32_t b = I(n, 1);
    n.set<int32_t>(2, b <= 0 ? 0 : I(n, 0) % b);
}
FN(i_min, n.set<int32_t>(2, I(n, 0) < I(n, 1) ? I(n, 0) : I(n, 1)))
FN(i_max, n.set<int32_t>(2, I(n, 0) > I(n, 1) ? I(n, 0) : I(n, 1)))
void i_pow(const Node& n)
{
    const int32_t a = I(n, 0), b = I(n, 1);
    uint32_t result = 1;
    if (b >= 0) {
        uint32_t p = static_cast<uint32_t>(a);
        for (uint32_t e = static_cast<uint32_t>(b); e != 0; e >>= 1) {
            if (e & 1u) result *= p;
            p *= p;
        }
    } else if (a > 1 || a < -1) {
        result = 0;
    } else {
        result = a == 0 ? 0x7fffffffu : 1u;
    }
    out_i(n, 2, result);
}
FN(i_neg, out_i(n, 1, 0u - U(n, 0)))
FN(i_abs, out_i(n, 1, I(n, 0) < 0 ? 0u - U(n, 0) : U(n, 0)))
FN(i_to_float, out_f(n, 1, static_cast<float>(I(n, 0))))
FN(i_sign, n.set<int32_t>(1, I(n, 0) < 0 ? -1 : 1))
void i_clamp(const Node& n)
{
    const int32_t x = I(n, 0), lo = I(n, 1), hi = I(n, 2);
    n.set<int32_t>(3, x < lo ? lo : (x > hi ? hi : x));
}
FN(i_eq, out_b(n, 2, I(n, 0) == I(n, 1)))
FN(i_ne, out_b(n, 2, I(n, 0) != I(n, 1)))
FN(i_gt, out_b(n, 2, I(n, 0) > I(n, 1)))
FN(i_lt, out_b(n, 2, I(n, 0) < I(n, 1)))
FN(i_ge, out_b(n, 2, I(n, 0) >= I(n, 1)))
FN(i_le, out_b(n, 2, I(n, 0) <= I(n, 1)))

/* ---- vector ------------------------------------------------------------------ */
template <class Op>
ages_vec3 each(ages_vec3 a, Op op)
{
    return ages_vec3{op(a.x), op(a.y), op(a.z)};
}
template <class Op>
ages_vec3 each(ages_vec3 a, ages_vec3 b, Op op)
{
    return ages_vec3{op(a.x, b.x), op(a.y, b.y), op(a.z, b.z)};
}

FN(v_make, out_v(n, 3, ages_vec3{F(n, 0), F(n, 1), F(n, 2)}))
FN(v_break, const ages_vec3 a = V(n, 0); out_f(n, 1, a.x); out_f(n, 2, a.y); out_f(n, 3, a.z))
FN(v_from_float, out_v(n, 1, ages_vec3{F(n, 0), F(n, 0), F(n, 0)}))
FN(v_add, out_v(n, 2, V(n, 0) + V(n, 1)))
FN(v_sub, out_v(n, 2, V(n, 0) - V(n, 1)))
FN(v_mul, out_v(n, 2, V(n, 0) * V(n, 1)))
FN(v_scale, out_v(n, 2, V(n, 0) * F(n, 1)))
FN(v_div, out_v(n, 2, each(V(n, 0), V(n, 1), safe_div)))
FN(v_mod, out_v(n, 2, each(V(n, 0), V(n, 1), safe_mod)))
FN(v_min, out_v(n, 2, each(V(n, 0), V(n, 1), minf)))
FN(v_max, out_v(n, 2, each(V(n, 0), V(n, 1), maxf)))
FN(v_neg, out_v(n, 1, -V(n, 0)))
FN(v_abs, out_v(n, 1, each(V(n, 0), absf)))
FN(v_floor, out_v(n, 1, each(V(n, 0), [](float x) { return __builtin_floorf(x); })))
FN(v_ceil, out_v(n, 1, each(V(n, 0), [](float x) { return __builtin_ceilf(x); })))
FN(v_round, out_v(n, 1, each(V(n, 0), round_half_up)))
FN(v_sign, out_v(n, 1, each(V(n, 0), [](float x) { return x >= 0.0f ? 1.0f : -1.0f; })))
void v_clamp(const Node& n)
{
    out_v(n, 3, each(each(V(n, 0), V(n, 1), maxf), V(n, 2), minf));
}
FN(v_lerp, out_v(n, 3, dmath::lerp(V(n, 0), V(n, 1), F(n, 2))))
void v_remap(const Node& n)
{
    const ages_vec3 x = V(n, 0), a = V(n, 1), b = V(n, 2), c = V(n, 3), d = V(n, 4);
    const bool clamp = B(n, 5);
    out_v(n, 6, ages_vec3{remap(x.x, a.x, b.x, c.x, d.x, clamp), remap(x.y, a.y, b.y, c.y, d.y, clamp),
                          remap(x.z, a.z, b.z, c.z, d.z, clamp)});
}
bool same(ages_vec3 a, ages_vec3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
FN(v_eq, out_b(n, 2, same(V(n, 0), V(n, 1))))
FN(v_ne, out_b(n, 2, !same(V(n, 0), V(n, 1))))
FN(v_nearly_zero, out_b(n, 2, nearly_zero(V(n, 0), maxf(F(n, 1), kTiny))))
FN(v_nearly_equal, out_b(n, 3, nearly_zero(V(n, 0) - V(n, 1), maxf(F(n, 2), kTiny))))
FN(v_deg, out_v(n, 1, V(n, 0) * (180.0f / kPi)))
FN(v_rad, out_v(n, 1, V(n, 0) * (kPi / 180.0f)))
FN(v_length_sq, out_f(n, 1, dmath::length_sq(V(n, 0))))
FN(v_length, out_f(n, 1, dmath::length(V(n, 0))))
FN(v_distance, out_f(n, 2, dmath::distance(V(n, 0), V(n, 1))))
FN(v_cross, out_v(n, 2, dmath::cross(V(n, 0), V(n, 1))))
FN(v_dot, out_f(n, 2, dmath::dot(V(n, 0), V(n, 1))))
FN(v_unit, const ages_vec3 a = V(n, 0);
   out_v(n, 1, nearly_zero(a) ? ages_vec3{0.0f, 0.0f, 0.0f} : dmath::normalize(a)))
FN(v_set_length, const ages_vec3 a = V(n, 0);
   out_v(n, 2, nearly_zero(a) ? ages_vec3{0.0f, 0.0f, 0.0f} : dmath::normalize(a) * F(n, 1)))
void v_clamp_length(const Node& n)
{
    const ages_vec3 a = V(n, 0);
    if (nearly_zero(a)) {
        out_v(n, 3, ages_vec3{0.0f, 0.0f, 0.0f});
        return;
    }
    const float length = dmath::length(a);
    out_v(n, 3, a * (clampf(length, F(n, 1), F(n, 2)) / length));
}
void v_mirror(const Node& n)
{
    const ages_vec3 a = V(n, 0), normal = V(n, 1);
    if (nearly_zero(normal)) {
        out_v(n, 2, ages_vec3{0.0f, 0.0f, 0.0f});
        return;
    }
    const ages_vec3 u = dmath::normalize(normal);
    out_v(n, 2, a - u * (2.0f * dmath::dot(a, u)));
}
void v_angle(const Node& n)
{
    const ages_vec3 a = V(n, 0), b = V(n, 1);
    if (nearly_zero(a) || nearly_zero(b)) {
        out_f(n, 2, 0.0f);
        return;
    }
    out_f(n, 2, det_acos(dmath::dot(dmath::normalize(a), dmath::normalize(b))));
}
// As the source, the inputs are not normalized first.
FN(v_parallel, const ages_vec3 a = V(n, 0); const ages_vec3 b = V(n, 1);
   out_b(n, 2, !nearly_zero(a) && !nearly_zero(b) && absf(dmath::dot(a, b)) >= kParallel))
FN(v_orthogonal, const ages_vec3 a = V(n, 0); const ages_vec3 b = V(n, 1);
   out_b(n, 2, !nearly_zero(a) && !nearly_zero(b) && absf(dmath::dot(a, b)) <= kOrthogonal))
FN(v_make_relative, out_v(n, 2, V(n, 0) - V(n, 1)))  // global, parent
FN(v_make_absolute, out_v(n, 2, V(n, 1) + V(n, 0)))  // local, parent

/* ---- quaternion -------------------------------------------------------------- */
FN(q_make, out_q(n, 4, ages_quat{F(n, 0), F(n, 1), F(n, 2), F(n, 3)}))
FN(q_from_axis_angle, const ages_vec3 axis = V(n, 0);
   out_q(n, 2, nearly_zero(axis) ? quat_identity() : dmath::quat_axis_angle(dmath::normalize(axis), F(n, 1))))
FN(q_from_two_vectors, const ages_vec3 a = V(n, 0); const ages_vec3 b = V(n, 1);
   out_q(n, 2, (nearly_zero(a) || nearly_zero(b))
                   ? quat_identity()
                   : quat_from_to(dmath::normalize(a), dmath::normalize(b))))
void q_to_axis_angle(const Node& n)
{
    ages_vec3 axis;
    float angle;
    quat_to_axis_angle(quat_normalize(Q(n, 0)), &axis, &angle);
    if (nearly_zero(axis)) {
        axis = ages_vec3{1.0f, 0.0f, 0.0f};
        angle = 0.0f;
    }
    out_v(n, 1, axis);
    out_f(n, 2, angle);
}
FN(q_mul, out_q(n, 2, Q(n, 0) * Q(n, 1)))  // applies b, then a
FN(q_inverse, out_q(n, 1, quat_inverse(Q(n, 0))))
FN(q_slerp, out_q(n, 3, quat_slerp(Q(n, 0), Q(n, 1), F(n, 2))))
bool same(ages_quat a, ages_quat b) { return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w; }
FN(q_eq, out_b(n, 2, same(Q(n, 0), Q(n, 1))))
FN(q_ne, out_b(n, 2, !same(Q(n, 0), Q(n, 1))))
FN(q_dot, out_f(n, 2, quat_dot(Q(n, 0), Q(n, 1))))
FN(q_unit, out_q(n, 1, quat_normalize(Q(n, 0))))
FN(q_rotate_vector, out_v(n, 2, Q(n, 0) * V(n, 1)))
void q_scale(const Node& n)
{
    ages_vec3 axis;
    float angle;
    quat_to_axis_angle(Q(n, 0), &axis, &angle);
    out_q(n, 2, nearly_zero(axis) ? quat_identity() : dmath::quat_axis_angle(axis, angle * F(n, 1)));
}

/* ---- transform ---------------------------------------------------------------- */
FN(t_make, out_t(n, 3, Transform(Q(n, 1), V(n, 0), V(n, 2))))  // translation, rotation, scale
FN(t_break, const Transform a = T(n, 0); out_v(n, 1, a.t); out_q(n, 2, a.q); out_v(n, 3, a.s))
FN(t_mul, out_t(n, 2, T(n, 0) * T(n, 1)))                           // a then b
FN(t_make_relative, out_t(n, 2, T(n, 0).relative_to(T(n, 1))))      // global, parent
FN(t_make_absolute, out_t(n, 2, T(n, 0) * T(n, 1)))                 // local, parent
FN(t_inverse, out_t(n, 1, T(n, 0).inverse()))
void t_lerp(const Node& n)
{
    const Transform a = T(n, 0), b = T(n, 1);
    const float w = F(n, 2);
    out_t(n, 3, Transform(quat_slerp(a.q, b.q, w), dmath::lerp(a.t, b.t, w), dmath::lerp(a.s, b.s, w)));
}
FN(t_rotate_vector, out_v(n, 2, T(n, 0).transform_vector(V(n, 1))))
FN(t_transform_point, out_v(n, 2, T(n, 0).transform_position(V(n, 1))))

/* ---- pins ---------------------------------------------------------------------- */
#define IN_(name, type) {name, AGES_RIGVM_TYPE_##type, AGES_RIGVM_PIN_INPUT, 0, {}}
#define OUT_(name, type) {name, AGES_RIGVM_TYPE_##type, AGES_RIGVM_PIN_OUTPUT, 0, {}}
// Unit rotation, zero translation, unit scale.
#define ONE_ 0x3f800000u
#define IN_QUAT(name) {name, AGES_RIGVM_TYPE_QUAT, AGES_RIGVM_PIN_INPUT, 0, {0, 0, 0, ONE_}}
#define IN_XFORM(name) \
    {name, AGES_RIGVM_TYPE_TRANSFORM, AGES_RIGVM_PIN_INPUT, 0, {0, 0, 0, ONE_, 0, 0, 0, 0, ONE_, ONE_, ONE_, 0}}

#define SIG(id, ...) const PinDef id[] = {__VA_ARGS__};
SIG(B_B, IN_("value", BOOL), OUT_("result", BOOL))
SIG(BB_B, IN_("a", BOOL), IN_("b", BOOL), OUT_("result", BOOL))
SIG(B_F, IN_("value", BOOL), OUT_("result", FLOAT))
SIG(B_I, IN_("value", BOOL), OUT_("result", INT))
SIG(F_F, IN_("value", FLOAT), OUT_("result", FLOAT))
SIG(FF_F, IN_("a", FLOAT), IN_("b", FLOAT), OUT_("result", FLOAT))
SIG(FF_B, IN_("a", FLOAT), IN_("b", FLOAT), OUT_("result", BOOL))
SIG(F_FI, IN_("value", FLOAT), OUT_("result", FLOAT), OUT_("int", INT))
SIG(F_I, IN_("value", FLOAT), OUT_("result", INT))
SIG(RANGE_F, IN_("value", FLOAT), IN_("minimum", FLOAT), IN_("maximum", FLOAT), OUT_("result", FLOAT))
SIG(LERP_F, IN_("a", FLOAT), IN_("b", FLOAT), IN_("t", FLOAT), OUT_("result", FLOAT))
SIG(REMAP_F, IN_("value", FLOAT), IN_("source_minimum", FLOAT), IN_("source_maximum", FLOAT),
    IN_("target_minimum", FLOAT), IN_("target_maximum", FLOAT), IN_("clamp", BOOL), OUT_("result", FLOAT))
SIG(NZ_F, IN_("value", FLOAT), IN_("tolerance", FLOAT), OUT_("result", BOOL))
SIG(NE_F, IN_("a", FLOAT), IN_("b", FLOAT), IN_("tolerance", FLOAT), OUT_("result", BOOL))
SIG(COSINE, IN_("a", FLOAT), IN_("b", FLOAT), IN_("c", FLOAT), OUT_("alpha", FLOAT), OUT_("beta", FLOAT),
    OUT_("gamma", FLOAT), OUT_("valid", BOOL))
SIG(II_I, IN_("a", INT), IN_("b", INT), OUT_("result", INT))
SIG(II_B, IN_("a", INT), IN_("b", INT), OUT_("result", BOOL))
SIG(I_I, IN_("value", INT), OUT_("result", INT))
SIG(I_F, IN_("value", INT), OUT_("result", FLOAT))
SIG(RANGE_I, IN_("value", INT), IN_("minimum", INT), IN_("maximum", INT), OUT_("result", INT))
SIG(FFF_V, IN_("x", FLOAT), IN_("y", FLOAT), IN_("z", FLOAT), OUT_("result", VEC3))
SIG(V_FFF, IN_("value", VEC3), OUT_("x", FLOAT), OUT_("y", FLOAT), OUT_("z", FLOAT))
SIG(F_V, IN_("value", FLOAT), OUT_("result", VEC3))
SIG(V_V, IN_("value", VEC3), OUT_("result", VEC3))
SIG(VV_V, IN_("a", VEC3), IN_("b", VEC3), OUT_("result", VEC3))
SIG(VV_B, IN_("a", VEC3), IN_("b", VEC3), OUT_("result", BOOL))
SIG(VV_F, IN_("a", VEC3), IN_("b", VEC3), OUT_("result", FLOAT))
SIG(VF_V, IN_("value", VEC3), IN_("factor", FLOAT), OUT_("result", VEC3))
SIG(V_F, IN_("value", VEC3), OUT_("result", FLOAT))
SIG(RANGE_V, IN_("value", VEC3), IN_("minimum", VEC3), IN_("maximum", VEC3), OUT_("result", VEC3))
SIG(LERP_V, IN_("a", VEC3), IN_("b", VEC3), IN_("t", FLOAT), OUT_("result", VEC3))
SIG(REMAP_V, IN_("value", VEC3), IN_("source_minimum", VEC3), IN_("source_maximum", VEC3),
    IN_("target_minimum", VEC3), IN_("target_maximum", VEC3), IN_("clamp", BOOL), OUT_("result", VEC3))
SIG(NZ_V, IN_("value", VEC3), IN_("tolerance", FLOAT), OUT_("result", BOOL))
SIG(NE_V, IN_("a", VEC3), IN_("b", VEC3), IN_("tolerance", FLOAT), OUT_("result", BOOL))
SIG(CLEN_V, IN_("value", VEC3), IN_("minimum", FLOAT), IN_("maximum", FLOAT), OUT_("result", VEC3))
SIG(FFFF_Q, IN_("x", FLOAT), IN_("y", FLOAT), IN_("z", FLOAT), IN_("w", FLOAT), OUT_("result", QUAT))
SIG(VF_Q, IN_("axis", VEC3), IN_("angle", FLOAT), OUT_("result", QUAT))
SIG(VV_Q, IN_("a", VEC3), IN_("b", VEC3), OUT_("result", QUAT))
SIG(Q_VF, IN_QUAT("value"), OUT_("axis", VEC3), OUT_("angle", FLOAT))
SIG(QQ_Q, IN_QUAT("a"), IN_QUAT("b"), OUT_("result", QUAT))
SIG(Q_Q, IN_QUAT("value"), OUT_("result", QUAT))
SIG(SLERP_Q, IN_QUAT("a"), IN_QUAT("b"), IN_("t", FLOAT), OUT_("result", QUAT))
SIG(QQ_B, IN_QUAT("a"), IN_QUAT("b"), OUT_("result", BOOL))
SIG(QQ_F, IN_QUAT("a"), IN_QUAT("b"), OUT_("result", FLOAT))
SIG(QV_V, IN_QUAT("rotation"), IN_("value", VEC3), OUT_("result", VEC3))
SIG(QF_Q, IN_QUAT("value"), IN_("factor", FLOAT), OUT_("result", QUAT))
SIG(MAKE_T, IN_("translation", VEC3), IN_QUAT("rotation"), IN_("scale", VEC3), OUT_("result", TRANSFORM))
SIG(BREAK_T, IN_XFORM("value"), OUT_("translation", VEC3), OUT_("rotation", QUAT), OUT_("scale", VEC3))
SIG(TT_T, IN_XFORM("a"), IN_XFORM("b"), OUT_("result", TRANSFORM))
SIG(T_T, IN_XFORM("value"), OUT_("result", TRANSFORM))
SIG(LERP_T, IN_XFORM("a"), IN_XFORM("b"), IN_("t", FLOAT), OUT_("result", TRANSFORM))
SIG(TV_V, IN_XFORM("transform"), IN_("value", VEC3), OUT_("result", VEC3))

#define NODE(name, category, pins, fn) \
    {name, category, 0, 0, pins, static_cast<uint32_t>(sizeof(pins) / sizeof(pins[0])), fn}

const NodeDef kNodes[] = {
    NODE("math.bool.not", "Math/Bool", B_B, bool_not),
    NODE("math.bool.and", "Math/Bool", BB_B, bool_and),
    NODE("math.bool.nand", "Math/Bool", BB_B, bool_nand),
    NODE("math.bool.not_both", "Math/Bool", BB_B, bool_nand2),
    NODE("math.bool.or", "Math/Bool", BB_B, bool_or),
    NODE("math.bool.equals", "Math/Bool", BB_B, bool_eq),
    NODE("math.bool.not_equals", "Math/Bool", BB_B, bool_ne),
    NODE("math.bool.to_float", "Math/Bool", B_F, bool_to_float),
    NODE("math.bool.to_int", "Math/Bool", B_I, bool_to_int),
    {"math.bool.toggled", "Math/Bool", AGES_RIGVM_NODE_STATEFUL, sizeof(ToggleState), B_B, 2, bool_toggled},

    NODE("math.float.add", "Math/Float", FF_F, f_add),
    NODE("math.float.sub", "Math/Float", FF_F, f_sub),
    NODE("math.float.mul", "Math/Float", FF_F, f_mul),
    NODE("math.float.div", "Math/Float", FF_F, f_div),
    NODE("math.float.mod", "Math/Float", FF_F, f_mod),
    NODE("math.float.min", "Math/Float", FF_F, f_min),
    NODE("math.float.max", "Math/Float", FF_F, f_max),
    NODE("math.float.pow", "Math/Float", FF_F, f_pow),
    NODE("math.float.sqrt", "Math/Float", F_F, f_sqrt),
    NODE("math.float.negate", "Math/Float", F_F, f_neg),
    NODE("math.float.abs", "Math/Float", F_F, f_abs),
    NODE("math.float.one_minus", "Math/Float", F_F, f_one_minus),
    NODE("math.float.floor", "Math/Float", F_FI, f_floor),
    NODE("math.float.ceil", "Math/Float", F_FI, f_ceil),
    NODE("math.float.round", "Math/Float", F_FI, f_round),
    NODE("math.float.to_int", "Math/Float", F_I, f_to_int),
    NODE("math.float.sign", "Math/Float", F_F, f_sign),
    NODE("math.float.clamp", "Math/Float", RANGE_F, f_clamp),
    NODE("math.float.wrap", "Math/Float", RANGE_F, f_wrap),
    NODE("math.float.lerp", "Math/Float", LERP_F, f_lerp),
    NODE("math.float.remap", "Math/Float", REMAP_F, f_remap),
    NODE("math.float.equals", "Math/Float", FF_B, f_eq),
    NODE("math.float.not_equals", "Math/Float", FF_B, f_ne),
    NODE("math.float.greater", "Math/Float", FF_B, f_gt),
    NODE("math.float.less", "Math/Float", FF_B, f_lt),
    NODE("math.float.greater_equal", "Math/Float", FF_B, f_ge),
    NODE("math.float.less_equal", "Math/Float", FF_B, f_le),
    NODE("math.float.is_nearly_zero", "Math/Float", NZ_F, f_nearly_zero),
    NODE("math.float.is_nearly_equal", "Math/Float", NE_F, f_nearly_equal),
    NODE("math.float.degrees", "Math/Float", F_F, f_deg),
    NODE("math.float.radians", "Math/Float", F_F, f_rad),
    NODE("math.float.sin", "Math/Float", F_F, f_sin),
    NODE("math.float.cos", "Math/Float", F_F, f_cos),
    NODE("math.float.tan", "Math/Float", F_F, f_tan),
    NODE("math.float.asin", "Math/Float", F_F, f_asin),
    NODE("math.float.acos", "Math/Float", F_F, f_acos),
    NODE("math.float.atan", "Math/Float", F_F, f_atan),
    NODE("math.float.atan2", "Math/Float", FF_F, f_atan2),
    NODE("math.float.law_of_cosine", "Math/Float", COSINE, f_law_of_cosine),
    NODE("math.float.exponential", "Math/Float", F_F, f_exp),

    NODE("math.int.add", "Math/Int", II_I, i_add),
    NODE("math.int.sub", "Math/Int", II_I, i_sub),
    NODE("math.int.mul", "Math/Int", II_I, i_mul),
    NODE("math.int.div", "Math/Int", II_I, i_div),
    NODE("math.int.mod", "Math/Int", II_I, i_mod),
    NODE("math.int.min", "Math/Int", II_I, i_min),
    NODE("math.int.max", "Math/Int", II_I, i_max),
    NODE("math.int.pow", "Math/Int", II_I, i_pow),
    NODE("math.int.negate", "Math/Int", I_I, i_neg),
    NODE("math.int.abs", "Math/Int", I_I, i_abs),
    NODE("math.int.to_float", "Math/Int", I_F, i_to_float),
    NODE("math.int.sign", "Math/Int", I_I, i_sign),
    NODE("math.int.clamp", "Math/Int", RANGE_I, i_clamp),
    NODE("math.int.equals", "Math/Int", II_B, i_eq),
    NODE("math.int.not_equals", "Math/Int", II_B, i_ne),
    NODE("math.int.greater", "Math/Int", II_B, i_gt),
    NODE("math.int.less", "Math/Int", II_B, i_lt),
    NODE("math.int.greater_equal", "Math/Int", II_B, i_ge),
    NODE("math.int.less_equal", "Math/Int", II_B, i_le),

    NODE("math.vec3.make", "Math/Vector", FFF_V, v_make),
    NODE("math.vec3.break", "Math/Vector", V_FFF, v_break),
    NODE("math.vec3.from_float", "Math/Vector", F_V, v_from_float),
    NODE("math.vec3.add", "Math/Vector", VV_V, v_add),
    NODE("math.vec3.sub", "Math/Vector", VV_V, v_sub),
    NODE("math.vec3.mul", "Math/Vector", VV_V, v_mul),
    NODE("math.vec3.scale", "Math/Vector", VF_V, v_scale),
    NODE("math.vec3.div", "Math/Vector", VV_V, v_div),
    NODE("math.vec3.mod", "Math/Vector", VV_V, v_mod),
    NODE("math.vec3.min", "Math/Vector", VV_V, v_min),
    NODE("math.vec3.max", "Math/Vector", VV_V, v_max),
    NODE("math.vec3.negate", "Math/Vector", V_V, v_neg),
    NODE("math.vec3.abs", "Math/Vector", V_V, v_abs),
    NODE("math.vec3.floor", "Math/Vector", V_V, v_floor),
    NODE("math.vec3.ceil", "Math/Vector", V_V, v_ceil),
    NODE("math.vec3.round", "Math/Vector", V_V, v_round),
    NODE("math.vec3.sign", "Math/Vector", V_V, v_sign),
    NODE("math.vec3.clamp", "Math/Vector", RANGE_V, v_clamp),
    NODE("math.vec3.lerp", "Math/Vector", LERP_V, v_lerp),
    NODE("math.vec3.remap", "Math/Vector", REMAP_V, v_remap),
    NODE("math.vec3.equals", "Math/Vector", VV_B, v_eq),
    NODE("math.vec3.not_equals", "Math/Vector", VV_B, v_ne),
    NODE("math.vec3.is_nearly_zero", "Math/Vector", NZ_V, v_nearly_zero),
    NODE("math.vec3.is_nearly_equal", "Math/Vector", NE_V, v_nearly_equal),
    NODE("math.vec3.degrees", "Math/Vector", V_V, v_deg),
    NODE("math.vec3.radians", "Math/Vector", V_V, v_rad),
    NODE("math.vec3.length_squared", "Math/Vector", V_F, v_length_sq),
    NODE("math.vec3.length", "Math/Vector", V_F, v_length),
    NODE("math.vec3.distance", "Math/Vector", VV_F, v_distance),
    NODE("math.vec3.cross", "Math/Vector", VV_V, v_cross),
    NODE("math.vec3.dot", "Math/Vector", VV_F, v_dot),
    NODE("math.vec3.unit", "Math/Vector", V_V, v_unit),
    NODE("math.vec3.set_length", "Math/Vector", VF_V, v_set_length),
    NODE("math.vec3.clamp_length", "Math/Vector", CLEN_V, v_clamp_length),
    NODE("math.vec3.mirror", "Math/Vector", VV_V, v_mirror),
    NODE("math.vec3.angle", "Math/Vector", VV_F, v_angle),
    NODE("math.vec3.parallel", "Math/Vector", VV_B, v_parallel),
    NODE("math.vec3.orthogonal", "Math/Vector", VV_B, v_orthogonal),
    NODE("math.vec3.make_relative", "Math/Vector", VV_V, v_make_relative),
    NODE("math.vec3.make_absolute", "Math/Vector", VV_V, v_make_absolute),

    NODE("math.quat.make", "Math/Quaternion", FFFF_Q, q_make),
    NODE("math.quat.from_axis_angle", "Math/Quaternion", VF_Q, q_from_axis_angle),
    NODE("math.quat.from_two_vectors", "Math/Quaternion", VV_Q, q_from_two_vectors),
    NODE("math.quat.to_axis_angle", "Math/Quaternion", Q_VF, q_to_axis_angle),
    NODE("math.quat.mul", "Math/Quaternion", QQ_Q, q_mul),
    NODE("math.quat.inverse", "Math/Quaternion", Q_Q, q_inverse),
    NODE("math.quat.slerp", "Math/Quaternion", SLERP_Q, q_slerp),
    NODE("math.quat.equals", "Math/Quaternion", QQ_B, q_eq),
    NODE("math.quat.not_equals", "Math/Quaternion", QQ_B, q_ne),
    NODE("math.quat.dot", "Math/Quaternion", QQ_F, q_dot),
    NODE("math.quat.unit", "Math/Quaternion", Q_Q, q_unit),
    NODE("math.quat.rotate_vector", "Math/Quaternion", QV_V, q_rotate_vector),
    NODE("math.quat.scale", "Math/Quaternion", QF_Q, q_scale),

    NODE("math.transform.make", "Math/Transform", MAKE_T, t_make),
    NODE("math.transform.break", "Math/Transform", BREAK_T, t_break),
    NODE("math.transform.mul", "Math/Transform", TT_T, t_mul),
    NODE("math.transform.make_relative", "Math/Transform", TT_T, t_make_relative),
    NODE("math.transform.make_absolute", "Math/Transform", TT_T, t_make_absolute),
    NODE("math.transform.inverse", "Math/Transform", T_T, t_inverse),
    NODE("math.transform.lerp", "Math/Transform", LERP_T, t_lerp),
    NODE("math.transform.rotate_vector", "Math/Transform", TV_V, t_rotate_vector),
    NODE("math.transform.transform_point", "Math/Transform", TV_V, t_transform_point),
};

}  // namespace

NodeTable math_nodes()
{
    return NodeTable{kNodes, static_cast<uint32_t>(sizeof(kNodes) / sizeof(kNodes[0]))};
}

}  // namespace rigvm
}  // namespace ages
