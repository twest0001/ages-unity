// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Plane.h (ComputeBarycentricInPlane,
//   FindClosestPointAndAlphaOnLineSegment, FindClosestPointOnTriangle), ChaosCore/Public/Chaos/Vector.h (SafeNormalize)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#ifndef AGES_CLOTH_COLLISION_MATH_HPP
#define AGES_CLOTH_COLLISION_MATH_HPP

#include "ages/cloth/math.hpp"
#include "ages/core/dmath.hpp"

namespace ages {
namespace cloth {

constexpr Real kThreshPointOnPlane = 0.10f;   // UE_THRESH_POINT_ON_PLANE
constexpr Real kBigReal = 3.402823466e+38f;    // TNumericLimits<float>::Max

inline Real rsqrt_of(Real x) { return dmath::sqrt(x); }
inline Real rabs(Real x) { return x < 0 ? -x : x; }
inline Real rmin(Real a, Real b) { return a < b ? a : b; }
inline Real rmax(Real a, Real b) { return a > b ? a : b; }
inline Real rclamp(Real x, Real lo, Real hi) { return x < lo ? lo : (x > hi ? hi : x); }
inline bool rfinite(Real x) { return __builtin_isfinite(x) != 0; }
inline bool vfinite(const Vec3& v) { return rfinite(v.x) && rfinite(v.y) && rfinite(v.z); }

// 5.9 TVector<T,3>::SafeNormalize(1e-4): the tolerance is on the squared length and
// the fallback is the first axis.
inline Real safe_normalize_ue(Vec3& v)
{
    const Real size_sq = v.size_squared();
    if (size_sq < Real(1.e-4)) {
        v = Vec3(1, 0, 0);   // AGES-AXIS-OK: collider frame
        return 0;
    }
    const Real size = rsqrt_of(size_sq);
    v = v / size;
    return size;
}

inline void closest_point_and_alpha_on_segment(const Vec3& p0, const Vec3& p1, const Vec3& p, Vec3& out, Real& alpha)
{
    const Vec3 p10 = p1 - p0;
    const Real proj = Vec3::dot(p10, p - p0);
    if (proj < 0) {
        alpha = 0;
        out = p0;
        return;
    }
    const Real denom = p10.size_squared();
    if (denom < Real(1.e-4)) {
        alpha = 0;
        out = p0;
        return;
    }
    const Real t = proj / denom;
    if (t > 1) {
        alpha = 1;
        out = p1;
        return;
    }
    alpha = t;
    out = p0 + p10 * t;
}

inline Vec3 closest_point_on_segment(const Vec3& p0, const Vec3& p1, const Vec3& p)
{
    Vec3 out;
    Real alpha;
    closest_point_and_alpha_on_segment(p0, p1, p, out, alpha);
    return out;
}

// 5.9 FindClosestPointOnTriangle(ClosestPointOnPlane, P0, P1, P2, P).
inline Vec3 closest_point_on_triangle(const Vec3& on_plane, const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p)
{
    const Real epsilon = Real(1.e-4);
    const Vec3 p10 = p1 - p0;
    const Vec3 p20 = p2 - p0;
    const Vec3 pp0 = on_plane - p0;
    const Real size10 = p10.size_squared();
    const Real size20 = p20.size_squared();
    const Real proj_sides = Vec3::dot(p10, p20);
    const Real proj1 = Vec3::dot(pp0, p10);
    const Real proj2 = Vec3::dot(pp0, p20);
    const Real denom = size10 * size20 - proj_sides * proj_sides;
    const Real b0 = (size20 * proj1 - proj_sides * proj2) / denom;
    const Real b1 = (size10 * proj2 - proj_sides * proj1) / denom;
    if (b0 >= -epsilon && b0 <= 1 + epsilon && b1 >= -epsilon && b1 <= 1 + epsilon && (b0 + b1) <= (1 + epsilon)) {
        return on_plane;
    }
    const Vec3 c10 = closest_point_on_segment(p0, p1, p);
    const Vec3 c20 = closest_point_on_segment(p0, p2, p);
    const Vec3 c21 = closest_point_on_segment(p1, p2, p);
    const Real d10 = (p - c10).size_squared();
    const Real d20 = (p - c20).size_squared();
    const Real d21 = (p - c21).size_squared();
    if (d10 < d20) {
        return d10 < d21 ? c10 : c21;
    }
    return d20 < d21 ? c20 : c21;
}

}  // namespace cloth
}  // namespace ages

#endif  // AGES_CLOTH_COLLISION_MATH_HPP
