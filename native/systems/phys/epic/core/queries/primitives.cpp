// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosCore/Private/Chaos/Raycasts.cpp, CoreCapsule.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: quadratics are solved about the closest approach (better precision for
// distant ray starts), and the capsule takes the earliest of its cylinder and caps.

#include "primitives.hpp"

#include <float.h>

#include "systems/phys/common/dmath64.hpp"

namespace ages {
namespace phys {
namespace core {

Vec3 closest_point_on_segment(const Vec3& a, const Vec3& b, const Vec3& p)
{
    const Vec3 e = b - a;
    const Real e2 = e.size_squared();
    if (!(e2 > 0)) return a;
    Real t = Vec3::dot(p - a, e) / e2;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    return a + e * t;
}

Vec3 closest_point_on_triangle(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& p)
{
    const Vec3 n = Vec3::cross(b - a, c - a);
    const Real n2 = n.size_squared();
    if (n2 > 0) {
        const Vec3 q = p - n * (Vec3::dot(p - a, n) / n2);
        if (Vec3::dot(Vec3::cross(b - a, q - a), n) >= 0 && Vec3::dot(Vec3::cross(c - b, q - b), n) >= 0 &&
            Vec3::dot(Vec3::cross(a - c, q - c), n) >= 0) {
            return q;
        }
    }
    const Vec3 on[3] = {closest_point_on_segment(a, b, p), closest_point_on_segment(b, c, p),
                        closest_point_on_segment(c, a, p)};
    int32_t best = 0;
    for (int32_t i = 1; i < 3; ++i) {
        if ((on[i] - p).size_squared() < (on[best] - p).size_squared()) best = i;
    }
    return on[best];
}

bool ray_sphere(const Vec3& center, Real radius, const Vec3& start, const Vec3& dir, Real length, Real& out_time,
                Vec3& out_normal)
{
    const Vec3 m = start - center;
    const Real r2 = radius * radius;
    if (m.size_squared() <= r2) {
        out_time = 0;
        return true;
    }
    const Real tc = -Vec3::dot(m, dir);
    if (tc < 0) return false;
    const Vec3 q = m + dir * tc;
    const Real disc = r2 - q.size_squared();
    if (disc < 0) return false;
    const Real t = tc - dm::sqrt(disc);
    if (t > length) return false;
    out_time = t > 0 ? t : 0;
    out_normal = (m + dir * out_time).get_safe_normal(0);
    return true;
}

bool ray_capsule(const Vec3& x0, const Vec3& x1, Real radius, const Vec3& start, const Vec3& dir, Real length,
                 Real& out_time, Vec3& out_normal)
{
    if ((start - closest_point_on_segment(x0, x1, start)).size_squared() <= radius * radius) {
        out_time = 0;
        return true;
    }
    bool hit = false;
    Real best = length;
    Vec3 best_normal;
    const Vec3 axis = x1 - x0;
    const Real h = axis.size();
    if (h > kSmallNumber) {
        const Vec3 n = axis / h;
        const Vec3 m = start - x0;
        const Real md = Vec3::dot(m, n), nd = Vec3::dot(dir, n);
        const Vec3 mp = m - n * md, dp = dir - n * nd;
        const Real a = dp.size_squared();
        if (a > Real(1e-14)) {
            const Real tc = -Vec3::dot(mp, dp) / a;
            const Vec3 q = mp + dp * tc;
            const Real disc = radius * radius - q.size_squared();
            if (disc >= 0) {
                const Real t = tc - dm::sqrt(disc / a);
                const Real s = md + nd * t;
                if (t >= 0 && t <= best && s >= 0 && s <= h) {
                    hit = true;
                    best = t;
                    best_normal = (mp + dp * t).get_safe_normal(0);
                }
            }
        }
    }
    const Vec3 ends[2] = {x0, x1};
    for (int32_t i = 0; i < 2; ++i) {
        Real t;
        Vec3 normal;
        if (ray_sphere(ends[i], radius, start, dir, best, t, normal) && (!hit || t < best)) {
            hit = true;
            best = t;
            best_normal = normal;
        }
    }
    if (!hit) return false;
    out_time = best;
    out_normal = best_normal;
    return true;
}

bool ray_box(const Vec3& min, const Vec3& max, const Vec3& start, const Vec3& dir, Real length, Real& out_time,
             Vec3& out_normal)
{
    Real enter = 0, exit = DBL_MAX;
    Vec3 normal;
    for (int32_t axis = 0; axis < 3; ++axis) {
        if (dm::abs(dir[axis]) <= Real(1e-12)) {
            if (start[axis] < min[axis] || start[axis] > max[axis]) return false;
            continue;
        }
        const Real inv = 1 / dir[axis];
        Real t1 = (min[axis] - start[axis]) * inv;
        Real t2 = (max[axis] - start[axis]) * inv;
        Real side = -1;
        if (t1 > t2) {
            const Real swap = t1;
            t1 = t2;
            t2 = swap;
            side = 1;
        }
        if (t1 > enter) {
            enter = t1;
            normal = Vec3();
            normal[axis] = side;
        }
        if (t2 < exit) exit = t2;
        if (enter > exit) return false;
    }
    if (enter > length || exit < 0) return false;
    out_time = enter;
    out_normal = normal;
    return true;
}

}  // namespace core
}  // namespace phys
}  // namespace ages
