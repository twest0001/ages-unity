// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Standing on moving bodies: an elevator and a turning disc, and keeping the
// base's velocity on leaving it.
#include "sim_common.hpp"

using namespace sim_rig;

constexpr uint64_t kBody = 42;
constexpr double kPi = 3.14159265358979323846;

// Puts box `index` and the body pose at a place, turned `angle` about up, with
// the velocities that carried it there.
static void place(Rig& r, uint32_t index, double right, double up, double forward, double angle, double vr, double vu,
                  double vf, double spin)
{
    toy_box& b = r.toy.boxes[index];
    b.center = toy_point(&r.toy, right, up, forward);
    b.rotation = ages_quat{float(r.toy.up.x * sin(angle * 0.5)), float(r.toy.up.y * sin(angle * 0.5)),
                           float(r.toy.up.z * sin(angle * 0.5)), float(cos(angle * 0.5))};
    ages_move_body_pose p = {};
    p.body = kBody;
    p.rotation = b.rotation;
    p.position = toy_to(b.center);
    p.linear_velocity = r.point(vr, vu, vf);
    p.angular_velocity = ages_vec3{float(r.toy.up.x * spin), float(r.toy.up.y * spin), float(r.toy.up.z * spin)};
    r.bodies.assign(1, p);
}

int main()
{
    test::section("ages_move_sim_platform elevator", [] {
        Rig r;
        const uint32_t box = toy_add_box(&r.toy, 0, -0.2, 0, 2, 0.2, 2, kBody);
        r.build();
        r.spawn(0, 0, 0);
        place(r, box, 0, -0.2, 0, 0, 0, 0, 0, 0);
        r.ticks(5);
        const double gap = r.feet();
        double worst = 0;
        for (int t = 1; t <= 600; ++t) {
            const double w = 2.0 * kPi / 240.0;
            const double height = 2.0 * sin(w * t);
            place(r, box, 0, height - 0.2, 0, 0, 0, 2.0 * w * cos(w * t) * 60.0, 0, 0);
            r.tick();
            worst = fmax(worst, fabs(r.feet() - height - gap));
        }
        CHECK(r.in_mode("walking"));
        CHECK(r.state().base_body == kBody);
        CHECK(worst < 0.01);
        NEAR(r.right(), 0.0, 0.01);
        NEAR(r.forward(), 0.0, 0.01);
    });
    test::section("ages_move_sim_platform turning disc", [] {
        Rig r;
        const uint32_t box = toy_add_box(&r.toy, 0, -0.2, 0, 3, 0.2, 3, kBody);
        r.build();
        r.spawn(1.5, 0, 0);
        place(r, box, 0, -0.2, 0, 0, 0, 0, 0, 0);
        r.ticks(5);
        const double spin = 1.0;  // rad/s
        double worst = 0;
        for (int t = 1; t <= 600; ++t) {
            const double angle = spin * t / 60.0;
            place(r, box, 0, -0.2, 0, angle, 0, 0, 0, spin);
            r.tick();
            const double radius = sqrt(r.right() * r.right() + r.forward() * r.forward());
            worst = fmax(worst, fabs(radius - 1.5));
            // Where the contact point has been carried to, in the body's frame.
            const toy_v3 start = toy_point(&r.toy, 1.5, 0, 0);
            const toy_v3 now = toy_rotate(r.toy.boxes[box].rotation, start);
            const double dr = r.right() - r.right_of(toy_to(now)), df = r.forward() - r.forward_of(toy_to(now));
            worst = fmax(worst, sqrt(dr * dr + df * df));
        }
        CHECK(r.state().base_body == kBody);
        CHECK(worst < 0.01);
    });
    test::section("ages_move_sim_platform leaving", [] {
        Rig r;
        const uint32_t box = toy_add_box(&r.toy, 0, -0.2, 0, 2, 0.2, 2, kBody);
        r.build();
        r.spawn(0, 0, 0);
        place(r, box, 0, -0.2, 0, 0, 0, 0, 0, 0);
        r.ticks(5);
        const double speed = 3.0;
        for (int t = 1; t <= 30; ++t) {
            place(r, box, speed * t / 60.0, -0.2, 0, 0, speed, 0, 0, 0);
            r.tick();
        }
        NEAR(r.right_of(r.state().velocity), 0.0, 1e-3);  // relative to the base
        NEAR(r.right(), speed * 30 / 60.0, 0.01);
        place(r, box, speed * 31 / 60.0, -0.2, 0, 0, speed, 0, 0, 0);
        r.tick({0, 0, AGES_MOVE_INPUT_JUMP_JUST_PRESSED});
        CHECK(r.in_mode("falling"));
        CHECK(r.state().base_body == 0);
        NEAR(r.right_of(r.state().velocity), speed, 0.05);
    });
    return test::g_failures ? 1 : 0;
}
