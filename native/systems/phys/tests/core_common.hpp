// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared helpers for the ages_physcore tests: a PCG random stream, GeomRef
// builders, independent distance functions and a PASS/FAIL line.
#ifndef AGES_PHYS_TESTS_CORE_COMMON_HPP
#define AGES_PHYS_TESTS_CORE_COMMON_HPP

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "ages/phys/geometry.hpp"

namespace test {

using ages::phys::GeomRef;
using ages::phys::GeomType;
using ages::phys::Real;
using ages::phys::RigidTransform3;
using ages::phys::Rotation3;
using ages::phys::Vec3;

inline int g_failures = 0;

#define EXPECT(cond, ...)                                                        \
    do {                                                                         \
        if (!(cond)) {                                                           \
            if (test::g_failures++ < 20) {                                       \
                fprintf(stderr, "%s:%d: FAIL: %s: ", __FILE__, __LINE__, #cond); \
                fprintf(stderr, __VA_ARGS__);                                    \
                fprintf(stderr, "\n");                                           \
            }                                                                    \
        }                                                                        \
    } while (0)

inline int finish(const char* name)
{
    if (g_failures == 0) {
        printf("AGES-PASS %s\n", name);
        return 0;
    }
    printf("AGES-FAIL %s (%d failures)\n", name, g_failures);
    return 1;
}

struct Rng {
    uint64_t state = 0x853c49e6748fea9bULL;
    uint32_t next()
    {
        const uint64_t old = state;
        state = old * 6364136223846793005ULL + 1442695040888963407ULL;
        const uint32_t x = uint32_t(((old >> 18) ^ old) >> 27);
        const uint32_t r = uint32_t(old >> 59);
        return (x >> r) | (x << ((32 - r) & 31));
    }
    Real unit() { return Real(next()) / 4294967296.0; }
    Real range(Real lo, Real hi) { return lo + (hi - lo) * unit(); }
    uint32_t below(uint32_t n) { return next() % n; }
    Vec3 vec(Real lo, Real hi)
    {
        const Real x = range(lo, hi), y = range(lo, hi), z = range(lo, hi);
        return Vec3(x, y, z);
    }
    Vec3 direction()
    {
        for (;;) {
            const Vec3 v = vec(-1, 1);
            const Real s = v.size_squared();
            if (s > 1e-4 && s <= 1) return v / sqrt(s);
        }
    }
    Rotation3 rotation()
    {
        const Vec3 axis = direction();   // two statements: argument order is unspecified
        return Rotation3::from_axis_angle(axis, range(-3.14, 3.14));
    }
};

inline GeomRef sphere(Real radius, const Vec3& centre = Vec3())
{
    GeomRef g = {};
    g.type = GeomType::Sphere;
    g.p0 = centre;
    g.radius = radius;
    g.margin = radius;
    g.scale = Vec3(1, 1, 1);
    return g;
}
inline GeomRef capsule(const Vec3& a, const Vec3& b, Real radius)
{
    GeomRef g = {};
    g.type = GeomType::Capsule;
    g.p0 = a;
    g.p1 = b;
    g.radius = radius;
    g.scale = Vec3(1, 1, 1);
    return g;
}
inline GeomRef box(const Vec3& half, Real margin = 0)
{
    GeomRef g = {};
    g.type = GeomType::Box;
    g.p0 = -half + Vec3(margin, margin, margin);
    g.p1 = half - Vec3(margin, margin, margin);
    g.margin = margin;
    g.scale = Vec3(1, 1, 1);
    return g;
}
inline RigidTransform3 at(const Vec3& p, const Rotation3& r = Rotation3())
{
    RigidTransform3 t;
    t.translation = p;
    t.rotation = r;
    return t;
}

// ---- independent reference geometry (not the library's code) ----------------

inline Real point_segment(const Vec3& p, const Vec3& a, const Vec3& b)
{
    const Vec3 e = b - a;
    Real t = Vec3::dot(p - a, e) / Vec3::dot(e, e);
    t = t < 0 ? 0 : (t > 1 ? 1 : t);
    return (p - (a + e * t)).size();
}
inline Real segment_segment(const Vec3& p0, const Vec3& p1, const Vec3& q0, const Vec3& q1)
{
    // The distance is convex in each parameter: ternary search over p, exact over q.
    Real lo = 0, hi = 1;
    for (int i = 0; i < 100; ++i) {
        const Real a = lo + (hi - lo) / 3, b = hi - (hi - lo) / 3;
        if (point_segment(p0 + (p1 - p0) * a, q0, q1) < point_segment(p0 + (p1 - p0) * b, q0, q1)) hi = b;
        else lo = a;
    }
    return point_segment(p0 + (p1 - p0) * lo, q0, q1);
}
// Signed distance from a point to the box [-half, half].
inline Real point_box(const Vec3& p, const Vec3& half)
{
    const Vec3 q(fabs(p.x) - half.x, fabs(p.y) - half.y, fabs(p.z) - half.z);
    const Vec3 outside(q.x > 0 ? q.x : 0, q.y > 0 ? q.y : 0, q.z > 0 ? q.z : 0);
    Real inside = q.x > q.y ? q.x : q.y;
    inside = inside > q.z ? inside : q.z;
    return outside.size() + (inside < 0 ? inside : 0);
}
// Signed distance between the segment a-b and the box [-half, half]: separation, or
// minus the smallest translation that separates them (separating-axis test).
inline Real segment_box(const Vec3& a, const Vec3& b, const Vec3& half)
{
    const Vec3 d = b - a;
    Vec3 axes[6] = {Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1)};
    int count = 3;
    for (int i = 0; i < 3; ++i) {
        const Vec3 c = Vec3::cross(d, axes[i]);
        if (c.size_squared() > 1e-12) axes[count++] = c / c.size();
    }
    bool separated = false;
    Real depth = 1e300;
    for (int i = 0; i < count; ++i) {
        const Vec3& n = axes[i];
        const Real r = half.x * fabs(n.x) + half.y * fabs(n.y) + half.z * fabs(n.z);
        const Real s0 = Vec3::dot(n, a), s1 = Vec3::dot(n, b);
        const Real lo = s0 < s1 ? s0 : s1, hi = s0 < s1 ? s1 : s0;
        if (lo > r || hi < -r) separated = true;
        const Real push = (hi + r) < (r - lo) ? (hi + r) : (r - lo);
        if (push < depth) depth = push;
    }
    if (!separated) return -depth;
    Real lo = 0, hi = 1;
    for (int i = 0; i < 100; ++i) {
        const Real u = lo + (hi - lo) / 3, v = hi - (hi - lo) / 3;
        if (point_box(a + d * u, half) < point_box(a + d * v, half)) hi = v;
        else lo = u;
    }
    return point_box(a + d * lo, half);
}

}  // namespace test

#endif
