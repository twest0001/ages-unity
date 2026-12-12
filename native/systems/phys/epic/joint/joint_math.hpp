// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Evolution/SolverBody.h,
//           Engine/Source/Runtime/Experimental/ChaosCore/Public/Chaos/Rotation.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The maths the ported joint solver needs on top of ages/phys/math.hpp, and the
// FConstraintSolverBody accessors over the lead's SolverBodyState. Trigonometry is
// our own double-precision series so results match across C libraries.
#ifndef AGES_PHYS_JOINT_MATH_HPP
#define AGES_PHYS_JOINT_MATH_HPP

#include "ages/phys/joint_settings.hpp"
#include "ages/phys/solver.hpp"

namespace ages {
namespace phys {
namespace joint {

// --- scalars ---------------------------------------------------------------------
constexpr Real kBigNumber = Real(3.4e38f);          // UE_BIG_NUMBER
constexpr Real kFloatMax = Real(3.402823466e+38f);  // FLT_MAX: "no limit"
constexpr RealSingle kZeroMassThreshold = RealSingle(1.175494351e-38f);   // FSolverBody::ZeroMassThreshold

inline Real sqrt_r(Real x) { return __builtin_sqrt(x); }
inline Real abs_r(Real x) { return __builtin_fabs(x); }
inline Real min_r(Real a, Real b) { return a < b ? a : b; }
inline Real max_r(Real a, Real b) { return a > b ? a : b; }
inline Real clamp_r(Real x, Real lo, Real hi) { return x < lo ? lo : (x > hi ? hi : x); }
inline Real lerp_r(Real a, Real b, Real t) { return a + (b - a) * t; }
inline bool nearly_equal(Real a, Real b, Real tolerance) { return abs_r(a - b) <= tolerance; }

// atan on [0, inf): two argument halvings, then the series.
inline Real atan_pos(Real x)
{
    bool flip = false;
    if (x > 1) {
        x = 1 / x;
        flip = true;
    }
    x = x / (1 + sqrt_r(1 + x * x));
    x = x / (1 + sqrt_r(1 + x * x));
    x = x / (1 + sqrt_r(1 + x * x));
    const Real x2 = x * x;   // x <= tan(pi/32), so 8 terms reach double precision
    Real sum = Real(1) / 15;
    for (int32_t k = 13; k >= 1; k -= 2) sum = Real(1) / Real(k) - x2 * sum;
    const Real a = 8 * x * sum;
    return flip ? kPi / 2 - a : a;
}
inline Real atan2_r(Real y, Real x)
{
    if (x == 0 && y == 0) return 0;
    const Real a = abs_r(x) >= abs_r(y) ? atan_pos(abs_r(y) / abs_r(x)) : kPi / 2 - atan_pos(abs_r(x) / abs_r(y));
    const Real b = x >= 0 ? a : kPi - a;
    return y >= 0 ? b : -b;
}
inline Real asin_r(Real x)
{
    x = clamp_r(x, -1, 1);
    return atan2_r(x, sqrt_r((1 - x) * (1 + x)));
}
inline Real acos_r(Real x)
{
    x = clamp_r(x, -1, 1);
    return atan2_r(sqrt_r((1 - x) * (1 + x)), x);
}
inline void sincos_r(Real a, Real& out_sin, Real& out_cos)
{
    const Real turns = a / (2 * kPi);
    a -= 2 * kPi * Real(int64_t(turns + (turns >= 0 ? Real(0.5) : Real(-0.5))));   // [-pi, pi]
    Real sign = 1;
    if (a > kPi / 2) {
        a = kPi - a;
        sign = -1;
    } else if (a < -kPi / 2) {
        a = -kPi - a;
        sign = -1;
    }
    const Real a2 = a * a;
    Real s = 1;
    Real c = 1;
    for (int32_t k = 11; k >= 1; --k) {
        s = 1 - a2 / Real((2 * k) * (2 * k + 1)) * s;
        c = 1 - a2 / Real((2 * k - 1) * (2 * k)) * c;
    }
    out_sin = a * s;
    out_cos = sign * c;
}
inline Real tan_r(Real a)
{
    Real s, c;
    sincos_r(a, s, c);
    return s / c;
}

// --- solver constants (5.9 p.Chaos.Joint.* defaults) ---------------------------------
constexpr Real kJointDegenerateRotationLimit = Real(-0.998f);   // cos(176 deg)
constexpr Real kJointVelProjectionAlpha = Real(0.1f);
constexpr bool kJointDisableSoftLimits = false;
constexpr bool kJointPlasticity_ClampToLimits = true;
constexpr Real kJointLinearVelocityThresholdToApplyRestitution = Real(1e-2f);
constexpr Real kJointAngularVelocityThresholdToApplyRestitution = Real(1e-2f);

// --- constraint-space axes (FJointConstants) ------------------------------------------
inline Vec3 OtherSwingAxis(JointAngularConstraintIndex i)
{
    return i == JointAngularConstraintIndex::Swing1 ? JointConstants::swing2_axis() : JointConstants::swing1_axis();
}
inline int32_t AxisIndex(JointAngularConstraintIndex i)
{
    return i == JointAngularConstraintIndex::Twist ? 0 : (i == JointAngularConstraintIndex::Swing1 ? 2 : 1);
}

// --- vectors ----------------------------------------------------------------------
struct Vec2 {
    Real x, y;
    Vec2() : x(0), y(0) {}
    Vec2(Real in_x, Real in_y) : x(in_x), y(in_y) {}
    Real size_squared() const { return x * x + y * y; }
    Real size() const { return __builtin_sqrt(size_squared()); }
};
inline Vec2 operator*(const Vec2& a, const Vec2& b) { return Vec2(a.x * b.x, a.y * b.y); }
inline Vec2 operator/(const Vec2& a, const Vec2& b) { return Vec2(a.x / b.x, a.y / b.y); }
inline Vec2 operator/(const Vec2& a, Real s) { return Vec2(a.x / s, a.y / s); }
inline Vec2 operator*(Real s, const Vec2& a) { return Vec2(a.x * s, a.y * s); }
inline Real dot2(const Vec2& a, const Vec2& b) { return a.x * b.x + a.y * b.y; }
inline Vec2 abs2(const Vec2& a) { return Vec2(__builtin_fabs(a.x), __builtin_fabs(a.y)); }

inline Vec3 vec3_zero() { return Vec3(); }
inline Real dot_with(const Vec3& a, const Vec3& b) { return Vec3::dot(a, b); }
inline Vec3 cross_with(const Vec3& a, const Vec3& b) { return Vec3::cross(a, b); }
inline Vec3 vec3_splat(Real s) { return Vec3(s, s, s); }
inline Real dot(const Vec3& a, const Vec3& b) { return Vec3::dot(a, b); }
inline Vec3 cross(const Vec3& a, const Vec3& b) { return Vec3::cross(a, b); }
inline Real size_sq(const Vec3& a) { return Vec3::dot(a, a); }
inline Real size(const Vec3& a) { return sqrt_r(size_sq(a)); }
inline Real min_component(const Vec3& v) { return min_r(v.x, min_r(v.y, v.z)); }
inline Real max_component(const Vec3& v) { return max_r(v.x, max_r(v.y, v.z)); }
inline Vec3 abs_v(const Vec3& v) { return Vec3(abs_r(v.x), abs_r(v.y), abs_r(v.z)); }
inline Vec3 max_v(const Vec3& a, const Vec3& b) { return Vec3(max_r(a.x, b.x), max_r(a.y, b.y), max_r(a.z, b.z)); }
inline bool is_zero(const Vec3& v) { return v.x == 0 && v.y == 0 && v.z == 0; }
inline bool nearly_zero(const Vec3& v, Real tolerance = kKindaSmallNumber)
{
    return abs_r(v.x) <= tolerance && abs_r(v.y) <= tolerance && abs_r(v.z) <= tolerance;
}
inline bool nearly_equal(const Vec3& a, const Vec3& b, Real tolerance) { return nearly_zero(a - b, tolerance); }
inline bool normalize_safe(Vec3& v, Real epsilon = Real(1.e-4))
{
    const Real len = size(v);
    if (!(len > epsilon)) return false;
    v = v / len;
    return true;
}

inline Vec3 operator*(Real s, const Vec3& v) { return v * s; }
inline Vec3 operator/(const Vec3& a, const Vec3& b) { return Vec3(a.x / b.x, a.y / b.y, a.z / b.z); }
inline Vec3 velocity_between(const Vec3& a, const Vec3& b, Real dt) { return (b - a) / dt; }
// Index lists used by the solver (TVec3<bool>).
struct Bool3 {
    bool b[3];
    bool operator[](int32_t i) const { return b[i]; }
    bool& operator[](int32_t i) { return b[i]; }
};

// --- rotations ---------------------------------------------------------------------
inline Vec3 rotate(const Rotation3& q, const Vec3& v)
{
    const Vec3 u(q.x, q.y, q.z);
    const Vec3 t = cross(u, v) * Real(2);
    return v + t * q.w + cross(u, t);
}
inline Vec3 operator*(const Rotation3& q, const Vec3& v) { return rotate(q, v); }
inline Rotation3 inverse(const Rotation3& q) { return Rotation3(-q.x, -q.y, -q.z, q.w); }
inline Rotation3 normalized(const Rotation3& q)
{
    const Real len = sqrt_r(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (!(len > kSmallNumber)) return Rotation3();
    const Real s = 1 / len;
    return Rotation3(q.x * s, q.y * s, q.z * s, q.w * s);
}
inline Real quat_dot(const Rotation3& a, const Rotation3& b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
// EnforceShortestArcWith: put q in the same hemisphere as other.
inline void shortest_arc(Rotation3& q, const Rotation3& other)
{
    if (quat_dot(q, other) < 0) q = Rotation3(-q.x, -q.y, -q.z, -q.w);
}
// CalculateAngularVelocity: dQ/dt = (w * Q) / 2.
inline Vec3 angular_velocity(const Rotation3& r0, Rotation3 r1, Real dt)
{
    shortest_arc(r1, r0);
    const Real s = Real(2) / dt;
    const Rotation3 dq((r1.x - r0.x) * s, (r1.y - r0.y) * s, (r1.z - r0.z) * s, (r1.w - r0.w) * s);
    const Rotation3 w = dq * inverse(r0);
    return Vec3(w.x, w.y, w.z);
}
inline void to_swing_twist_x(const Rotation3& q, Rotation3& swing, Rotation3& twist)
{
    twist = q.x != 0 ? normalized(Rotation3(q.x, 0, 0, q.w)) : Rotation3();
    swing = q * inverse(twist);
}
inline Real quat_angle(const Rotation3& q) { return 2 * acos_r(q.w); }
inline bool to_axis_angle_safe(const Rotation3& q, Vec3& axis, Real& angle, const Vec3& default_axis, Real epsilon_sq)
{
    angle = quat_angle(q);
    const Real len_sq = q.x * q.x + q.y * q.y + q.z * q.z;
    if (len_sq > epsilon_sq) {
        const Real s = 1 / sqrt_r(len_sq);
        axis = Vec3(q.x * s, q.y * s, q.z * s);
        return true;
    }
    axis = default_axis;
    return false;
}
// Column i of the rotation matrix: the rotated local axis i.
inline Vec3 rotation_axis(const Rotation3& q, int32_t i)
{
    return rotate(q, Vec3(i == 0 ? 1 : 0, i == 1 ? 1 : 0, i == 2 ? 1 : 0));   // AGES-AXIS-OK: joint frame
}
// FRotation3::IntegrateRotationWithAngularVelocity (q + (w * q) dt / 2, normalised).
inline Rotation3 integrate_rotation(const Rotation3& q, const Vec3& w, Real dt)
{
    const Rotation3 wq = Rotation3(w.x, w.y, w.z, 0) * q;
    const Real h = dt * Real(0.5);
    return normalized(Rotation3(q.x + wq.x * h, q.y + wq.y * h, q.z + wq.z * h, q.w + wq.w * h));
}

// --- matrices (symmetric world inertia) ---------------------------------------------
inline Matrix33 matrix_zero() { return Matrix33{{{0, 0, 0}, {0, 0, 0}, {0, 0, 0}}}; }
inline Matrix33 matrix_diagonal(const Vec3& d) { return Matrix33{{{d.x, 0, 0}, {0, d.y, 0}, {0, 0, d.z}}}; }
inline Vec3 mul(const Matrix33& m, const Vec3& v)
{
    return Vec3(m.m[0][0] * v.x + m.m[0][1] * v.y + m.m[0][2] * v.z,
                m.m[1][0] * v.x + m.m[1][1] * v.y + m.m[1][2] * v.z,
                m.m[2][0] * v.x + m.m[2][1] * v.y + m.m[2][2] * v.z);
}
inline Matrix33& operator*=(Matrix33& m, Real s)
{
    for (auto& row : m.m)
        for (Real& e : row) e *= s;
    return m;
}
// Utilities::ComputeWorldSpaceInertia: R diag(i) R^T.
inline Matrix33 world_inertia(const Rotation3& q, const Vec3& i)
{
    const Vec3 a = rotation_axis(q, 0), b = rotation_axis(q, 1), c = rotation_axis(q, 2);
    Matrix33 m;
    for (int32_t r = 0; r < 3; ++r)
        for (int32_t k = 0; k < 3; ++k) m.m[r][k] = a[r] * i.x * a[k] + b[r] * i.y * b[k] + c[r] * i.z * c[k];
    return m;
}

// --- solver bodies ------------------------------------------------------------------
// FConstraintSolverBody: a body as one joint sees it, with its mass scales. The
// state is float (velocities, deltas, inertia) and double (positions), as in 5.9.
class SolverBodyRef {
public:
    void set(SolverBodyState* body) { body_ = body; }
    void reset() { body_ = nullptr; }
    bool valid() const { return body_ != nullptr; }
    SolverBodyState& state() const { return *body_; }

    Real inv_m_scale() const { return inv_m_scale_; }
    void set_inv_m_scale(Real v) { inv_m_scale_ = RealSingle(v); }
    void set_inv_i_scale(Real v) { inv_i_scale_ = RealSingle(v); }
    RealSingle shock_propagation_scale() const { return shock_scale_; }
    void set_shock_propagation_scale(Real v) { shock_scale_ = RealSingle(v); }

    Real inv_m() const { return Real((shock_scale_ * inv_m_scale_) * body_->inv_m); }
    Vec3 inv_i_local() const
    {
        const RealSingle s = shock_scale_ * inv_i_scale_;
        return Vec3(Real(s * body_->inv_i_local.x), Real(s * body_->inv_i_local.y), Real(s * body_->inv_i_local.z));
    }
    bool is_dynamic() const { return (shock_scale_ * inv_m_scale_) * body_->inv_m > kZeroMassThreshold; }
    int32_t level() const { return body_->level; }

    const Vec3& x() const { return body_->x; }
    const Rotation3& r() const { return body_->r; }
    const Vec3& p() const { return body_->p; }
    const Rotation3& q() const { return body_->q; }
    Vec3 v() const { return Vec3(body_->v); }
    Vec3 w() const { return Vec3(body_->w); }
    Vec3 dp() const { return Vec3(body_->dp); }
    Vec3 dq() const { return Vec3(body_->dq); }
    Vec3 corrected_p() const { return body_->p + Vec3(body_->dp); }
    Rotation3 corrected_q() const
    {
        const SolverVec3& d = body_->dq;
        const bool dynamic = body_->inv_m > kZeroMassThreshold;
        return dynamic && !(d.x == 0 && d.y == 0 && d.z == 0) ? integrate_rotation(body_->q, Vec3(d), 1) : body_->q;
    }

    void apply_position_delta(const Vec3& d) { body_->dp += SolverVec3(d); }
    void apply_rotation_delta(const Vec3& d) { body_->dq += SolverVec3(d); }
    void apply_position_correction_delta(const Vec3& d)
    {
        body_->cp += SolverVec3(d);
        body_->dp += SolverVec3(d);
    }
    void apply_rotation_correction_delta(const Vec3& d)
    {
        body_->cq += SolverVec3(d);
        body_->dq += SolverVec3(d);
    }
    void apply_velocity_delta(const Vec3& dv, const Vec3& dw)
    {
        body_->v += SolverVec3(dv);
        body_->w += SolverVec3(dw);
    }
    void apply_linear_velocity_delta(const Vec3& dv) { body_->v += SolverVec3(dv); }
    void apply_angular_velocity_delta(const Vec3& dw) { body_->w += SolverVec3(dw); }

private:
    SolverBodyState* body_ = nullptr;
    RealSingle inv_m_scale_ = 1;
    RealSingle inv_i_scale_ = 1;
    RealSingle shock_scale_ = 1;
};

}  // namespace joint
}  // namespace phys
}  // namespace ages

#endif  // AGES_PHYS_JOINT_MATH_HPP
