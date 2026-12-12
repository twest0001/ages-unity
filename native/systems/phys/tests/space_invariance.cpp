// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The same scene in three host spaces (Z-up centimetres, Y-up left- and
// right-handed metres) agrees within 1e-4
// relative after 120 steps (docs/systems/phys/DESIGN.md section 8.5).
#include "solver_scene.hpp"

using namespace test;

constexpr int kProbed = 11;

struct Result {
    double pos[kProbed][3];   // right, up, forward, metres
    double up[kProbed][3];    // the body's local up axis, same components
};

static ages_vec3 cross(ages_vec3 a, ages_vec3 b)
{
    return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static ages_vec3 rotate(ages_quat q, ages_vec3 v)
{
    const ages_vec3 u = v3(q.x, q.y, q.z);
    const ages_vec3 t = mul(cross(u, v), 2);
    return add(add(v, mul(t, q.w)), cross(u, t));
}

static Result run(const ages_space& space)
{
    Phys p(space);
    register_geometry(p);
    const ages_phys_world w = p.world();
    p.body(w, AGES_PHYS_BODY_STATIC, p.ruf(0, -0.5f, 0), p.box(12, 0.5f, 12));
    ages_phys_body bodies[kProbed];
    int n = 0;
    // A stack, a few bodies that collide on the way down, and a thrown one.
    // A stack, one body of each shape dropped apart from the others, a thrown ball
    // and a pendulum. A tumbling pile is left out: it amplifies the last bit of
    // the unit conversion past any fixed tolerance.
    for (int i = 0; i < 5; ++i)
        bodies[n++] = p.body(w, AGES_PHYS_BODY_DYNAMIC, p.ruf(-4, 0.25f + 0.5f * float(i), 0),
                             p.box(0.3f, 0.25f, 0.3f));
    for (int i = 0; i < 4; ++i)
        bodies[n++] = p.body(w, AGES_PHYS_BODY_DYNAMIC, p.ruf(2.5f * float(i), 0.9f, 3), mixed_shape(p, i));
    const ages_phys_shape_desc ball = p.sphere(0.3f);
    ages_phys_body_desc thrown = p.body_desc(AGES_PHYS_BODY_DYNAMIC, p.ruf(5, 1, -3), &ball, 1);
    thrown.linear_velocity = p.ruf(-2, 2, 3);
    bodies[n++] = p.create(w, thrown);

    const ages_phys_body bob = p.body(w, AGES_PHYS_BODY_DYNAMIC, p.ruf(1.5f, 4, -4), ball);
    ages_phys_joint_desc joint = {};
    joint.size = sizeof(joint);
    joint.version = AGES_PHYS_JOINT_DESC_VERSION;
    joint.body0 = bob;
    joint.frame0.rot = identity();
    joint.frame0.scale = v3(1, 1, 1);
    joint.frame1 = joint.frame0;
    joint.frame0.pos = p.ruf(-1.5f, 0, 0);
    joint.frame1.pos = p.ruf(0, 4, -4);
    for (int i = 0; i < 3; ++i) {
        joint.linear_motion[i] = AGES_PHYS_MOTION_LOCKED;
        joint.angular_motion[i] = AGES_PHYS_MOTION_FREE;
    }
    joint.stiffness = 1;
    joint.angular_drive_position = identity();
    ages_phys_joint handle = {};
    CHECK_OK(p.api->joint_create(p.ctx, w, &joint, &handle));
    bodies[n++] = bob;
    CHECK(n == kProbed);

    p.step(w, 120);

    Result r = {};
    for (int i = 0; i < kProbed; ++i) {
        const ages_phys_body_state s = p.state(w, bodies[i]);
        const ages_vec3 up = rotate(s.transform.rot, p.host.space.up);
        r.pos[i][0] = p.right_of(s.transform.pos);
        r.pos[i][1] = p.up_of(s.transform.pos);
        r.pos[i][2] = p.forward_of(s.transform.pos);
        r.up[i][0] = dot(up, p.host.space.right);
        r.up[i][1] = dot(up, p.host.space.up);
        r.up[i][2] = dot(up, p.host.space.forward);
    }
    return r;
}

int main()
{
    const Result ue = run(space_ue());
    const Result others[2] = {run(space_unity()), run(space_godot())};
    double worst = 0;
    for (int k = 0; k < 2; ++k) {
        for (int i = 0; i < kProbed; ++i) {
            double scale = 1;
            for (int a = 0; a < 3; ++a)
                if (fabs(ue.pos[i][a]) > scale) scale = fabs(ue.pos[i][a]);
            for (int a = 0; a < 3; ++a) {
                const double dp = fabs(others[k].pos[i][a] - ue.pos[i][a]) / scale;
                const double dr = fabs(others[k].up[i][a] - ue.up[i][a]);
                if (dp > worst) worst = dp;
                if (dr > worst) worst = dr;
                if (!(dp <= 1e-4 && dr <= 1e-4))
                    fprintf(stderr, "space %d body %d axis %d: position %.6f / %.6f, up %.6f / %.6f\n", k, i, a,
                            others[k].pos[i][a], ue.pos[i][a], others[k].up[i][a], ue.up[i][a]);
            }
        }
    }
    fprintf(stderr, "space invariance: worst relative difference %.3g\n", worst);
    CHECK(worst <= 1e-4);
    printf("AGES-PASS ages_phys_space_invariance\n");
    return 0;
}
