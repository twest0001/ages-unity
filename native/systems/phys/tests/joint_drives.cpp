// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Acceptance 5: a motor reaches its target speed; twist position, SLerp and linear
// drives converge; batched targets retarget them.
#include "joint_common.hpp"

using namespace test;

namespace {

// A weightless 1 kg ball on a world joint at its centre.
struct Rig {
    Phys p{space_unity()};
    ages_phys_world w = p.world();
    ages_phys_body body = mass_body(p, w, v3(0, 5, 0), 1, 0.2f, AGES_PHYS_BODY_NO_GRAVITY);

    ages_phys_joint_desc desc() const
    {
        ages_phys_joint_desc d = joint_desc(body, {});
        d.frame1.pos = v3(0, 5, 0);
        return d;
    }
    ages_quat rot() const { return p.state(w, body).transform.rot; }
};

void motor()
{
    Rig r;
    ages_phys_joint_desc d = r.desc();
    d.angular_motion[0] = AGES_PHYS_MOTION_FREE;
    d.flags |= AGES_PHYS_JOINT_ANG_TWIST_VEL | AGES_PHYS_JOINT_ANG_DRIVE_ACCEL;
    d.angular_drive_velocity = v3(2, 0, 0);
    d.angular_drive_damping = v3(50, 0, 0);
    const ages_phys_joint j = make_joint(r.p, r.w, d);
    r.p.step(r.w, 120);
    float speed = r.p.state(r.w, r.body).angular_velocity.x;
    printf("  motor: %.4f rad/s about right (target 2)\n", double(speed));
    CHECK_NEAR(speed, 2, 0.04);

    ages_phys_joint_target t = {};
    t.joint = j;
    t.mask = AGES_PHYS_TARGET_ANGULAR_VELOCITY;
    t.angular_velocity = v3(-3, 0, 0);
    CHECK_OK(r.p.api->joints_set_targets(r.p.ctx, r.w, &t, 1));
    r.p.step(r.w, 120);
    speed = r.p.state(r.w, r.body).angular_velocity.x;
    printf("  motor retargeted: %.4f rad/s (target -3)\n", double(speed));
    CHECK_NEAR(speed, -3, 0.06);
}

void twist_position()
{
    Rig r;
    ages_phys_joint_desc d = r.desc();
    d.angular_motion[0] = AGES_PHYS_MOTION_FREE;
    d.flags |= AGES_PHYS_JOINT_ANG_TWIST_POS | AGES_PHYS_JOINT_ANG_TWIST_VEL | AGES_PHYS_JOINT_ANG_DRIVE_ACCEL;
    d.angular_drive_stiffness = v3(100, 0, 0);
    d.angular_drive_damping = v3(20, 0, 0);
    d.angular_drive_position = axis_angle(v3(1, 0, 0), 60 * kDeg);
    make_joint(r.p, r.w, d);
    r.p.step(r.w, 240);
    const float error = angle_between(r.rot(), d.angular_drive_position) / kDeg;
    printf("  twist position: %.3f deg from the target\n", double(error));
    CHECK(error <= 1);
}

void slerp()
{
    Rig r;
    ages_phys_joint_desc d = r.desc();
    free_angular(d);
    d.flags |= AGES_PHYS_JOINT_ANG_SLERP_POS | AGES_PHYS_JOINT_ANG_SLERP_VEL | AGES_PHYS_JOINT_ANG_DRIVE_ACCEL;
    d.angular_drive_stiffness = v3(0, 0, 100);
    d.angular_drive_damping = v3(0, 0, 20);
    d.angular_drive_position = axis_angle(v3(1, 1, 1), 70 * kDeg);
    const ages_phys_joint j = make_joint(r.p, r.w, d);
    r.p.step(r.w, 240);
    float error = angle_between(r.rot(), d.angular_drive_position) / kDeg;
    printf("  slerp: %.3f deg from the target\n", double(error));
    CHECK(error <= 2);

    ages_phys_joint_target t = {};
    t.joint = j;
    t.mask = AGES_PHYS_TARGET_ANGULAR_POSITION;
    t.angular_position = axis_angle(v3(-1, 2, 0.5f), 100 * kDeg);
    CHECK_OK(r.p.api->joints_set_targets(r.p.ctx, r.w, &t, 1));
    r.p.step(r.w, 360);
    error = angle_between(r.rot(), t.angular_position) / kDeg;
    printf("  slerp retargeted: %.3f deg from the target\n", double(error));
    CHECK(error <= 2);
}

void linear()
{
    Rig r;
    ages_phys_joint_desc d = r.desc();
    d.linear_motion[0] = AGES_PHYS_MOTION_FREE;
    d.flags |= AGES_PHYS_JOINT_LIN_POS_DRIVE_X | AGES_PHYS_JOINT_LIN_VEL_DRIVE_X | AGES_PHYS_JOINT_LIN_DRIVE_ACCEL;
    d.linear_drive_stiffness = v3(100, 0, 0);
    d.linear_drive_damping = v3(20, 0, 0);
    d.linear_drive_position = v3(1, 0, 0);
    make_joint(r.p, r.w, d);
    r.p.step(r.w, 240);
    const ages_vec3 at = r.p.state(r.w, r.body).transform.pos;
    printf("  linear position: x %.4f m (target 1), y %.4f\n", double(at.x), double(at.y));
    CHECK_NEAR(at.x, 1, 0.01);
    CHECK_NEAR(at.y, 5, 0.01);

    Rig v;
    ages_phys_joint_desc dv = v.desc();
    dv.linear_motion[0] = AGES_PHYS_MOTION_FREE;
    dv.flags |= AGES_PHYS_JOINT_LIN_VEL_DRIVE_X | AGES_PHYS_JOINT_LIN_DRIVE_ACCEL;
    dv.linear_drive_damping = v3(50, 0, 0);
    dv.linear_drive_velocity = v3(1, 0, 0);
    make_joint(v.p, v.w, dv);
    v.p.step(v.w, 120);
    const float speed = v.p.state(v.w, v.body).linear_velocity.x;
    printf("  linear velocity: %.4f m/s (target 1)\n", double(speed));
    CHECK_NEAR(speed, 1, 0.02);
}

}  // namespace

int main()
{
    motor();
    twist_position();
    slerp();
    linear();
    printf("AGES-PASS ages_phys_joint_drives\n");
    return 0;
}
