// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// GJK / EPA distance and penetration of sphere, box and capsule pairs against
// analytic values.

#include "core_common.hpp"

#include "epic/core/gjk/gjk.hpp"

using namespace test;
using ages::phys::core::GjkResult;
using ages::phys::core::RelativeXf;
using ages::phys::core::SupportShape;

namespace {

const Real kTol = 1e-6;

GjkResult solve(const GeomRef& a, const RigidTransform3& ta, const GeomRef& b, const RigidTransform3& tb)
{
    SupportShape sa, sb;
    ages::phys::core::make_support_shape(a, sa);
    ages::phys::core::make_support_shape(b, sb);
    RelativeXf xf;
    xf.q = ta.rotation.inverse() * tb.rotation;
    xf.t = ta.rotation.unrotate_vector(tb.translation - ta.translation);
    GjkResult r;
    ages::phys::core::gjk_penetration(sa, sb, xf, 0, r);
    return r;
}

void check(const GjkResult& r, Real expected, const char* what, int i)
{
    EXPECT(fabs(r.phi - expected) < kTol, "%s case %d: phi %.12g expected %.12g", what, i, r.phi, expected);
    EXPECT(fabs(r.normal.size() - 1) < 1e-9, "%s case %d: normal length %g", what, i, r.normal.size());
    // The witness points agree with the separation along the normal.
    EXPECT(fabs(Vec3::dot(r.point_b - r.point_a, r.normal) - r.phi) < 1e-5, "%s case %d: witness %.9g vs %.9g", what, i,
           Vec3::dot(r.point_b - r.point_a, r.normal), r.phi);
}

}  // namespace

int main()
{
    Rng rng;
    const int n = 20000;
    for (int i = 0; i < n; ++i) {
        const Real r1 = rng.range(1, 50), r2 = rng.range(1, 50);
        const Vec3 c = rng.vec(-100, 100);
        const Rotation3 qa = rng.rotation(), qb = rng.rotation();
        const Vec3 pa = rng.vec(-20, 20);

        // sphere - sphere
        const Vec3 pb = pa + c;
        check(solve(sphere(r1), at(pa, qa), sphere(r2), at(pb, qb)), c.size() - r1 - r2, "sphere-sphere", i);

        // sphere - capsule
        const Vec3 e = rng.vec(-60, 60);
        const Vec3 w0 = pb + qb.rotate_vector(-e), w1 = pb + qb.rotate_vector(e);
        check(solve(sphere(r1), at(pa, qa), capsule(-e, e, r2), at(pb, qb)), point_segment(pa, w0, w1) - r1 - r2,
              "sphere-capsule", i);

        // capsule - capsule
        const Vec3 f = rng.vec(-60, 60);
        const Real d = segment_segment(pa + qa.rotate_vector(-f), pa + qa.rotate_vector(f), w0, w1);
        check(solve(capsule(-f, f, r1), at(pa, qa), capsule(-e, e, r2), at(pb, qb)), d - r1 - r2, "capsule-capsule", i);

        // box - sphere (in the box's frame), including centres inside the box
        const Vec3 half = rng.vec(5, 60);
        const Vec3 local = rng.vec(-90, 90);
        const Vec3 world = pa + qa.rotate_vector(local);
        check(solve(box(half), at(pa, qa), sphere(r1), at(world, qb)), point_box(local, half) - r1, "box-sphere", i);

        // box - capsule, including deep overlaps
        const Vec3 half_e = rng.vec(-50, 50);
        const Rotation3 qc = rng.rotation();
        const Vec3 l0 = local + qc.rotate_vector(-half_e), l1 = local + qc.rotate_vector(half_e);
        check(solve(box(half), at(pa, qa), capsule(-half_e, half_e, r1), at(world, qa * qc)),
              segment_box(l0, l1, half) - r1, "box-capsule", i);

        // box - box, both aligned with A's axes
        const Vec3 half_b = rng.vec(5, 60);
        const Vec3 off = rng.vec(-130, 130);
        const Vec3 gap(fabs(off.x) - half.x - half_b.x, fabs(off.y) - half.y - half_b.y,
                       fabs(off.z) - half.z - half_b.z);
        Real expected;
        if (gap.x > 0 || gap.y > 0 || gap.z > 0) {
            expected = Vec3(gap.x > 0 ? gap.x : 0, gap.y > 0 ? gap.y : 0, gap.z > 0 ? gap.z : 0).size();
        } else {
            expected = gap.x > gap.y ? gap.x : gap.y;
            expected = expected > gap.z ? expected : gap.z;
        }
        check(solve(box(half), at(pa, qa), box(half_b), at(pa + qa.rotate_vector(off), qa)), expected, "box-box", i);
    }

    // Degenerate configurations resolve to the sum of the radii.
    check(solve(sphere(5), at(Vec3()), sphere(7), at(Vec3())), -12, "coincident spheres", 0);
    const GjkResult cross = solve(capsule(Vec3(-10, 0, 0), Vec3(10, 0, 0), 2), at(Vec3()),
                                  capsule(Vec3(0, -10, 0), Vec3(0, 10, 0), 3), at(Vec3()));
    check(cross, -5, "crossing capsules", 0);
    EXPECT(fabs(fabs(cross.normal.z) - 1) < 1e-9, "crossing capsules separate along their cross product (%g %g %g)",
           cross.normal.x, cross.normal.y, cross.normal.z);
    check(solve(capsule(Vec3(-10, 0, 0), Vec3(10, 0, 0), 2), at(Vec3()), sphere(3), at(Vec3(4, 0, 0))), -5,
          "sphere on a capsule axis", 0);
    return finish("ages_phys_core_gjk");
}
