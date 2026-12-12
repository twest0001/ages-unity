// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Acceptance 6: a joint holds below its break force or torque, breaks within one
// step above it and says so once; plasticity moves the drive target.
#include "joint_common.hpp"

using namespace test;

namespace {

constexpr float kWeight = 10 * 9.81f;

// A 10 kg ball locked to the world at `arm` metres along forward from the pivot.
struct Rig {
    Phys p{space_unity()};
    ages_phys_world w = p.world();
    ages_phys_body body{};
    ages_phys_joint joint{};

    Rig(float arm, float break_force, float break_torque)
    {
        body = mass_body(p, w, v3(0, 5, arm), 10, 0.1f, AGES_PHYS_BODY_INERTIA_CONDITIONING);
        ages_phys_joint_desc d = joint_desc(body, {});
        d.frame0.pos = v3(0, 0, -arm);
        d.frame1.pos = v3(0, 5, 0);
        d.linear_break_force = break_force;
        d.angular_break_torque = break_torque;
        d.flags |= AGES_PHYS_JOINT_PROJECTION;
        d.linear_projection = 1;
        d.angular_projection = 1;
        joint = make_joint(p, w, d);
    }
    void push_down(float newtons)
    {
        ages_phys_body_cmd c = p.cmd(body, AGES_PHYS_CMD_ADD_FORCE);
        c.v = v3(0, -newtons, 0);
        p.apply(w, c);
    }
    bool broken() const { return (joint_state(p, w, joint).flags & AGES_PHYS_JOINT_STATE_BROKEN) != 0; }
};

void breaks(float arm, float break_force, float break_torque, const char* name)
{
    Rig r(arm, break_force, break_torque);
    r.p.step(r.w, 120);
    CHECK(!r.broken());
    CHECK(drain(r.p, r.w, AGES_PHYS_EVENT_JOINT_BROKEN) == 0);

    // The state reports the momentum the joint gave body0 in the last step.
    const ages_phys_joint_state s = joint_state(r.p, r.w, r.joint);
    CHECK_NEAR(s.linear_impulse.y * 60, kWeight, 0.05f * kWeight);   // the long arm is still settling

    // Add 100 N: past the threshold in this step.
    int events = 0, step_broken = 0;
    for (int i = 1; i <= 10; ++i) {
        r.push_down(100);
        r.p.step(r.w);
        events += drain(r.p, r.w, AGES_PHYS_EVENT_JOINT_BROKEN);
        if (!step_broken && r.broken()) step_broken = i;
    }
    printf("  %s: broke on loaded step %d, %d event(s)\n", name, step_broken, events);
    CHECK(step_broken >= 1 && step_broken <= 2);
    CHECK(events == 1);
    CHECK(joint_state(r.p, r.w, r.joint).flags & AGES_PHYS_JOINT_STATE_DISABLED);
    r.p.step(r.w, 30);
    CHECK(r.p.state(r.w, r.body).transform.pos.y < 4);   // it fell
}

// A twist spring toward zero; a torque turns it far, then lets go.
float after_torque(float plasticity_limit)
{
    Phys p(space_unity());
    const ages_phys_world w = p.world();
    const ages_phys_body b =
        mass_body(p, w, v3(0, 5, 0), 5, 0.5f, AGES_PHYS_BODY_NO_GRAVITY | AGES_PHYS_BODY_NEVER_SLEEP);
    ages_phys_joint_desc d = joint_desc(b, {});
    d.frame1.pos = v3(0, 5, 0);
    d.angular_motion[0] = AGES_PHYS_MOTION_FREE;
    d.flags |= AGES_PHYS_JOINT_ANG_TWIST_POS | AGES_PHYS_JOINT_ANG_TWIST_VEL | AGES_PHYS_JOINT_ANG_DRIVE_ACCEL;
    d.angular_drive_stiffness = v3(30, 0, 0);
    d.angular_drive_damping = v3(10, 0, 0);
    d.angular_plasticity_limit = plasticity_limit;
    make_joint(p, w, d);
    for (int i = 0; i < 90; ++i) {
        ages_phys_body_cmd c = p.cmd(b, AGES_PHYS_CMD_ADD_TORQUE);
        c.v = v3(20, 0, 0);   // 0.5 kg m^2: about 1.3 rad against this spring
        p.apply(w, c);
        p.step(w);
    }
    p.step(w, 240);
    return angle_between(p.state(w, b).transform.rot, identity());
}

}  // namespace

int main()
{
    breaks(0, 150, 0, "force");
    breaks(1, 0, 150, "torque");

    // Just under the threshold nothing breaks.
    Rig r(0, kWeight * 1.1f, 0);
    r.p.step(r.w, 300);
    CHECK(!r.broken());

    const float springy = after_torque(0);
    const float plastic = after_torque(0.3f);
    printf("  plasticity: spring returns to %.3f rad, plastic joint rests at %.3f rad\n", double(springy),
           double(plastic));
    CHECK(springy < 0.02f);
    CHECK(plastic > 0.5f);
    printf("AGES-PASS ages_phys_joint_break\n");
    return 0;
}
