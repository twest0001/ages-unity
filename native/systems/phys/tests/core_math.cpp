// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Quaternion, transform and AABB results against hand-computed values of the UE
// semantics (FQuat composition order, FTransform "a then b").

#include "core_common.hpp"

#include "systems/phys/common/dmath64.hpp"

using namespace test;
using ages::phys::AABB3;
namespace dm = ages::phys::dm;

namespace {

const Real kTol = 1e-12;
const Real kR = 0.70710678118654752440;   // sin 45

void near(const Vec3& v, Real x, Real y, Real z, int line)
{
    EXPECT(fabs(v.x - x) < kTol && fabs(v.y - y) < kTol && fabs(v.z - z) < kTol, "line %d: (%.17g %.17g %.17g)", line,
           v.x, v.y, v.z);
}
void near(const Rotation3& q, Real x, Real y, Real z, Real w, int line)
{
    EXPECT(fabs(q.x - x) < kTol && fabs(q.y - y) < kTol && fabs(q.z - z) < kTol && fabs(q.w - w) < kTol,
           "line %d: (%.17g %.17g %.17g %.17g)", line, q.x, q.y, q.z, q.w);
}

}  // namespace

int main()
{
    const Real half_pi = 1.57079632679489661923;
    const Rotation3 z90 = Rotation3::from_axis_angle(Vec3(0, 0, 1), half_pi);
    const Rotation3 x90 = Rotation3::from_axis_angle(Vec3(1, 0, 0), half_pi);

    near(z90, 0, 0, kR, kR, __LINE__);
    near(z90.rotate_vector(Vec3(1, 0, 0)), 0, 1, 0, __LINE__);
    near(z90.unrotate_vector(Vec3(0, 1, 0)), 1, 0, 0, __LINE__);
    // a * b rotates by b first.
    near(z90 * x90, 0.5, 0.5, 0.5, 0.5, __LINE__);
    near(x90 * z90, 0.5, -0.5, 0.5, 0.5, __LINE__);
    near((z90 * x90).rotate_vector(Vec3(0, 1, 0)), 0, 0, 1, __LINE__);
    near(Rotation3::from_axis_angle(Vec3(0, 0, 1), half_pi * 2 / 3), 0, 0, 0.5, 0.86602540378443864676, __LINE__);
    near(Rotation3::from_rotated_vector(Vec3(0, 0, half_pi)), 0, 0, kR, kR, __LINE__);
    near(Rotation3::from_rotated_vector(Vec3()), 0, 0, 0, 1, __LINE__);
    // q + 0.5 dt (w, 0) q, normalised.
    near(Rotation3::integrate_rotation_with_angular_velocity(Rotation3(), Vec3(0, 0, 1), 0.1), 0, 0,
         0.05 / sqrt(1.0025), 1 / sqrt(1.0025), __LINE__);
    near(Rotation3(0, 0, 0, 2).get_normalized(), 0, 0, 0, 1, __LINE__);
    near(Rotation3(0, 0, 0, 0).get_normalized(), 0, 0, 0, 1, __LINE__);

    near(Vec3(3, 0, 4).get_safe_normal(), 0.6, 0, 0.8, __LINE__);
    near(Vec3(1e-5, 0, 0).get_safe_normal(), 0, 0, 0, __LINE__);
    near(Vec3(1, 2, 3).get_orthogonal_vector(), 0, 3, -2, __LINE__);
    near(Vec3(3, 2, 1).get_orthogonal_vector(), 2, -3, 0, __LINE__);

    RigidTransform3 a;
    a.rotation = z90;
    a.translation = Vec3(10, 0, 0);
    a.scale = Vec3(2, 1, 1);
    RigidTransform3 b;
    b.rotation = x90;
    b.translation = Vec3(0, 5, 0);
    b.scale = Vec3(1, 1, 3);
    near(a.transform_position(Vec3(1, 1, 1)), 9, 2, 1, __LINE__);
    near(a.transform_position_no_scale(Vec3(1, 1, 1)), 9, 1, 1, __LINE__);
    near(a.transform_vector(Vec3(1, 1, 1)), -1, 2, 1, __LINE__);
    near(a.inverse_transform_position(Vec3(9, 2, 1)), 1, 1, 1, __LINE__);
    near(a.inverse_transform_position_no_scale(Vec3(9, 1, 1)), 1, 1, 1, __LINE__);
    const RigidTransform3 ab = a * b;
    near(ab.rotation, 0.5, -0.5, 0.5, 0.5, __LINE__);
    near(ab.translation, 10, 5, 0, __LINE__);
    near(ab.scale, 2, 1, 3, __LINE__);
    near(ab.transform_position(Vec3(1, 1, 1)), 9, 2, 2, __LINE__);

    RigidTransform3 rigid_a = a, rigid_b = b;
    rigid_a.scale = rigid_b.scale = Vec3(1, 1, 1);
    const RigidTransform3 inv = rigid_a.inverse();
    near(inv.transform_position(rigid_a.transform_position(Vec3(4, -5, 6))), 4, -5, 6, __LINE__);
    const RigidTransform3 rel = rigid_a.get_relative_transform(rigid_b);
    near((rel * rigid_b).transform_position(Vec3(1, 2, 3)), rigid_a.transform_position(Vec3(1, 2, 3)).x,
         rigid_a.transform_position(Vec3(1, 2, 3)).y, rigid_a.transform_position(Vec3(1, 2, 3)).z, __LINE__);

    const AABB3 box{Vec3(-1, -2, -3), Vec3(1, 2, 3)};
    RigidTransform3 t = at(Vec3(10, 0, 0), z90);
    near(box.transformed_aabb(t).min, 8, -1, -3, __LINE__);
    near(box.transformed_aabb(t).max, 12, 1, 3, __LINE__);
    t.scale = Vec3(2, 1, -1);
    near(box.transformed_aabb(t).min, 8, -2, -3, __LINE__);
    near(box.transformed_aabb(t).max, 12, 2, 3, __LINE__);
    EXPECT(AABB3::empty_aabb().is_empty(), "empty");
    EXPECT(AABB3::empty_aabb().transformed_aabb(t).is_empty(), "empty transformed");
    AABB3 grown = AABB3::empty_aabb();
    grown.grow_to_include(Vec3(1, 1, 1));
    grown.thicken_symmetrically(Vec3(-1, 2, 0));
    near(grown.min, 0, -1, 1, __LINE__);
    near(grown.max, 2, 3, 1, __LINE__);
    EXPECT(box.contains(Vec3(1, 2, 3)) && !box.contains(Vec3(1.001, 0, 0)), "contains");
    EXPECT(box.intersects(AABB3{Vec3(1, 2, 3), Vec3(2, 3, 4)}), "touching boxes intersect");

    const Vec3 start(-10, 0, 0), dir(1, 0, 0), inv_dir(1, 0, 0);
    const bool parallel[3] = {false, true, true};
    Real time = 0;
    Vec3 hit;
    EXPECT(box.raycast_fast(start, dir, inv_dir, parallel, 20, 0.05, time, hit) && fabs(time - 9) < kTol, "slab %g", time);
    near(hit, -1, 0, 0, __LINE__);
    EXPECT(!box.raycast_fast(start, dir, inv_dir, parallel, 8, 0.125, time, hit), "too short");

    // Deterministic trig against the C library (loose: libm may differ in the last bits).
    Rng rng;
    for (int i = 0; i < 100000; ++i) {
        const Real x = rng.range(-100, 100);
        const Real y = rng.range(-100, 100);
        EXPECT(fabs(dm::sin(x) - sin(x)) < 2e-14, "sin %.17g", x);
        EXPECT(fabs(dm::cos(x) - cos(x)) < 2e-14, "cos %.17g", x);
        EXPECT(fabs(dm::atan2(y, x) - atan2(y, x)) < 2e-14, "atan2 %.17g %.17g", y, x);
        const Real u = x / 100;
        EXPECT(fabs(dm::acos(u) - acos(u)) < 1e-13 && fabs(dm::asin(u) - asin(u)) < 1e-13, "acos %.17g", u);
    }
    return finish("ages_phys_core_math");
}
