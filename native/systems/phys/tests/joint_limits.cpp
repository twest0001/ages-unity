// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Acceptance 4: a hinge stops within 1 degree of its limit, a cone-twist joint
// holds its swing within 1 degree, and soft limits behave as springs of the given
// stiffness (force mode: the spring's own units).
#include "joint_common.hpp"

using namespace test;

namespace {

constexpr float kArm = 0.5f;

// A 1 kg ball held `arm` metres along `dir` from a pivot at height 5.
struct Pendulum {
    ages_phys_body body;
    ages_phys_joint joint;
};

Pendulum pendulum(const Phys& p, ages_phys_world w, ages_vec3 dir, ages_phys_joint_desc d)
{
    const ages_vec3 pivot = v3(0, 5, 0);
    Pendulum out;
    out.body = mass_body(p, w, add(pivot, mul(dir, kArm)), 1, 0.1f, AGES_PHYS_BODY_INERTIA_CONDITIONING);
    d.body0 = out.body;
    d.frame0.pos = mul(dir, -kArm);
    d.frame1.pos = pivot;
    out.joint = make_joint(p, w, d);
    return out;
}

void hinge()
{
    Phys p(space_unity());
    const ages_phys_world w = p.world();
    ages_phys_joint_desc d = joint_desc({}, {});
    d.angular_motion[0] = AGES_PHYS_MOTION_LIMITED;   // twist about right
    d.angular_limits.x = 45 * kDeg;
    const Pendulum h = pendulum(p, w, v3(0, 0, 1), d);   // forward: falls by turning about +X

    float most = 0, axis_error = 0, angle = 0;
    for (int i = 0; i < 300; ++i) {
        p.step(w);
        const ages_quat q = p.state(w, h.body).transform.rot;
        const ages_vec3 arm = rotate(q, v3(0, 0, 1));
        angle = atan2f(-arm.y, arm.z) / kDeg;
        if (angle > most) most = angle;
        const float off = acosf(fminf(1.0f, rotate(q, v3(1, 0, 0)).x)) / kDeg;
        if (off > axis_error) axis_error = off;
    }
    printf("  hinge: peak %.2f deg, rest %.2f deg, axis error %.3f deg\n", double(most), double(angle),
           double(axis_error));
    CHECK(most <= 46 && angle >= 44 && angle <= 46);
    CHECK(axis_error <= 1);
}

// swing about `gravity` pulling the arm (along the twist axis) sideways.
void cone(ages_vec3 gravity, const char* name)
{
    Phys p(space_unity());
    ages_phys_world_desc wd = {};
    wd.size = sizeof(wd);
    wd.version = AGES_PHYS_WORLD_DESC_VERSION;
    wd.flags = AGES_PHYS_WORLD_EXPLICIT_GRAVITY;
    wd.gravity = gravity;
    wd.collision_cull_distance = -1;
    ages_phys_world w = {};
    CHECK_OK(p.api->world_create(p.ctx, &wd, &w));

    ages_phys_joint_desc d = joint_desc({}, {});
    d.angular_motion[0] = AGES_PHYS_MOTION_LOCKED;
    d.angular_motion[1] = d.angular_motion[2] = AGES_PHYS_MOTION_LIMITED;
    d.angular_limits.y = d.angular_limits.z = 30 * kDeg;
    const Pendulum c = pendulum(p, w, v3(1, 0, 0), d);

    float most = 0, angle = 0;
    for (int i = 0; i < 300; ++i) {
        p.step(w);
        const ages_vec3 arm = rotate(p.state(w, c.body).transform.rot, v3(1, 0, 0));
        angle = acosf(fminf(1.0f, arm.x)) / kDeg;
        if (angle > most) most = angle;
    }
    printf("  cone (%s): peak %.2f deg, rest %.2f deg\n", name, double(most), double(angle));
    CHECK(most <= 31 && angle >= 29 && angle <= 31);
}

void soft_linear()
{
    Phys p(space_unity());
    const ages_phys_world w = p.world();
    const ages_phys_body b = mass_body(p, w, v3(0, 5, 0), 2, 0.1f);
    ages_phys_joint_desc d = joint_desc(b, {});
    d.frame1.pos = v3(0, 5, 0);
    d.linear_motion[1] = AGES_PHYS_MOTION_LIMITED;
    d.linear_limit = 0.5f;
    d.flags |= AGES_PHYS_JOINT_SOFT_LINEAR;
    d.soft_linear_stiffness = 200;   // N/m
    d.soft_linear_damping = 30;
    make_joint(p, w, d);
    p.step(w, 300);
    const float drop = 5 - p.state(w, b).transform.pos.y;
    const float stretch = 2 * 9.81f / 200;
    printf("  soft linear: dropped %.4f m, spring says %.4f m\n", double(drop), double(0.5f + stretch));
    CHECK_NEAR(drop - 0.5f, stretch, 0.05f * stretch);
}

void soft_twist()
{
    Phys p(space_unity());
    const ages_phys_world w = p.world();
    ages_phys_joint_desc d = joint_desc({}, {});
    d.angular_motion[0] = AGES_PHYS_MOTION_LIMITED;
    d.angular_limits.x = 10 * kDeg;
    d.flags |= AGES_PHYS_JOINT_SOFT_TWIST;
    d.soft_twist_stiffness = 20;   // N m/rad
    d.soft_twist_damping = 4;
    const Pendulum h = pendulum(p, w, v3(0, 0, 1), d);
    p.step(w, 600);

    const ages_vec3 arm = rotate(p.state(w, h.body).transform.rot, v3(0, 0, 1));
    const float angle = atan2f(-arm.y, arm.z);
    // Gravity torque m g r cos(a) = k (a - limit).
    float expected = 10 * kDeg;
    for (int i = 0; i < 50; ++i) expected = 10 * kDeg + 9.81f * kArm * cosf(expected) / 20;
    printf("  soft twist: %.2f deg, spring says %.2f deg\n", double(angle / kDeg), double(expected / kDeg));
    CHECK_NEAR(angle - 10 * kDeg, expected - 10 * kDeg, 0.05f * (expected - 10 * kDeg));
}

}  // namespace

int main()
{
    hinge();
    cone(v3(0, -9.81f, 0), "swing about forward");
    cone(v3(0, 0, 9.81f), "swing about up");
    soft_linear();
    soft_twist();
    printf("AGES-PASS ages_phys_joint_limits\n");
    return 0;
}
