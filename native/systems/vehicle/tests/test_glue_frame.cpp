// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The frame adapter: round trips, the handedness sign, axial against polar
// vectors and positions far from the origin, in three host spaces.

#include <math.h>
#include <stdio.h>

#include "ages/core/dmath.hpp"
#include "../src/frame.hpp"
#include "test_glue_util.hpp"

using namespace ages::vehicle;
namespace dm = ages::dmath;

namespace {

bool near(ages_vec3 a, ages_vec3 b, float tol)
{
    return fabsf(a.x - b.x) <= tol && fabsf(a.y - b.y) <= tol && fabsf(a.z - b.z) <= tol;
}

void check_space(const glue::Space& space)
{
    Frame frame;
    CHECK(frame_from_space(space.value, &frame));
    CHECK(frame.h == space.h);
    CHECK(fabsf(frame.k - 100.0f * space.value.meters_per_unit) < 1e-4f);

    // The host's forward, right and up are the sim's X, Y and Z.
    CHECK(near(frame.basis_in(space.value.forward), dm::v3(1, 0, 0), 1e-6f));
    CHECK(near(frame.basis_in(space.value.right), dm::v3(0, 1, 0), 1e-6f));
    CHECK(near(frame.basis_in(space.value.up), dm::v3(0, 0, 1), 1e-6f));

    const ages_vec3 v = dm::v3(1.25f, -3.5f, 0.75f), o = dm::v3(5.0f, 2.0f, -7.0f);
    CHECK(near(frame.basis_out(frame.basis_in(v)), v, 1e-5f));
    CHECK(near(frame.vec_out(frame.vec_in(v)), v, 1e-5f));
    CHECK(near(frame.pos_out(frame.pos_in(v, o), o), v, 1e-5f));
    CHECK(near(frame.axial_out(frame.axial_in(v)), v, 1e-5f));
    CHECK(near(frame.torque_out(frame.torque_in(v)), v, 1e-4f));
    ages_quat q = dm::quat_normalize(ages_quat{ 0.2f, -0.4f, 0.1f, 0.9f });
    const ages_quat back = frame.quat_out(frame.quat_in(q));
    CHECK(fabsf(back.x - q.x) < 1e-6f && fabsf(back.y - q.y) < 1e-6f && fabsf(back.z - q.z) < 1e-6f
          && fabsf(back.w - q.w) < 1e-6f);

    // A rotation maps to the same physical rotation: rotating a host vector
    // then converting equals converting then rotating in the sim frame.
    const ages_vec3 p = dm::v3(0.3f, 0.8f, -0.5f);
    CHECK(near(frame.basis_in(dm::quat_rotate(q, p)), dm::quat_rotate(frame.quat_in(q), frame.basis_in(p)), 1e-5f));
    // Angular velocity w drives p along w x p in the host's own handedness. The
    // sim frame computes the same motion with its left-handed cross product.
    const ages_vec3 w = dm::v3(0.4f, -1.0f, 0.6f);
    const ages_vec3 host_motion = dm::scale(dm::cross(w, p), 1.0f);
    const ages_vec3 sim_motion = dm::cross(frame.axial_in(w), frame.basis_in(p));
    CHECK(near(frame.basis_in(host_motion), sim_motion, 1e-5f));

    // Far from the origin the per-step centring keeps small offsets exact: a
    // wheel 0.5 m from a chassis 50 km out.
    const float far = 50000.0f / space.value.meters_per_unit;
    const ages_vec3 centre = dm::v3(far, 0.0f, -far);
    const ages_vec3 wheel = dm::v3(far + 0.5f / space.value.meters_per_unit, 0.0f, -far);
    const ages_vec3 s = frame.pos_in(wheel, centre);
    CHECK(fabsf(dm::length(s) - 50.0f) < 1.0f);
}

} // namespace

int main()
{
    glue::section("vehicle glue frame: three spaces", [] {
        check_space(glue::ue_like());
        check_space(glue::y_up_left());
        check_space(glue::y_up_right());
        check_space(glue::z_up_right());
    });
    glue::section("vehicle glue frame: bad spaces are rejected", [] {
        Frame frame;
        ages_space s = glue::ue_like().value;
        s.up = dm::v3(0, 0, 2);
        CHECK(!frame_from_space(s, &frame));
        s = glue::ue_like().value;
        s.right = dm::v3(1, 0, 0);
        CHECK(!frame_from_space(s, &frame));
        s = glue::ue_like().value;
        s.handedness = AGES_HANDED_RIGHT;
        CHECK(!frame_from_space(s, &frame));
        s = glue::ue_like().value;
        s.meters_per_unit = 0.0f;
        CHECK(!frame_from_space(s, &frame));
        s.meters_per_unit = NAN;
        CHECK(!frame_from_space(s, &frame));
        s = glue::ue_like().value;
        s.size = 4;
        CHECK(!frame_from_space(s, &frame));
    });
    glue::section("vehicle glue frame: step data", [] {
        const glue::Space space = glue::y_up_left();
        Frame frame;
        CHECK(frame_from_space(space.value, &frame));
        ages_vehicle_body body = {};
        body.transform.rot = { 0, 0, 0, 1 };
        body.transform.pos = { 3, 1, 4 };
        body.linear_velocity = { 0, 0, 10 };
        body.angular_velocity = { 0, 1, 0 };
        body.center_of_mass = { 3, 1.5f, 4 };
        body.mass = 1500;
        const SimBody s = frame_body_to_sim(frame, body);
        CHECK(near(s.pose.pos, dm::v3(0, 0, 0), 0.0f));
        CHECK(near(s.linear_velocity, dm::v3(1000, 0, 0), 1e-3f));
        CHECK(near(s.angular_velocity, dm::v3(0, 0, 1), 1e-6f)); // yaw about up
        CHECK(near(s.center_of_mass, dm::v3(0, 0, 50), 1e-3f));

        SimForces forces = {};
        forces.force = dm::v3(1000, 200, 50000);
        forces.torque = dm::v3(10000, 0, 0);
        const ages_vehicle_body_force out = frame_forces_to_host(frame, forces);
        CHECK(near(out.force, dm::v3(2, 500, 10), 1e-3f));   // right, up, forward in a y-up host
        CHECK(near(out.torque, dm::v3(0, 0, 1), 1e-6f));     // about forward = +z

        ages_vehicle_wheel_hit hit = {};
        hit.flags = AGES_VEHICLE_HIT;
        hit.distance = 0.5f;
        hit.normal = { 0, 1, 0 };
        hit.position = { 3, 0, 4 };
        const SimHit sh = frame_hit_to_sim(frame, body.transform.pos, hit);
        CHECK(sh.flags == AGES_VEHICLE_HIT && near(sh.normal, dm::v3(0, 0, 1), 1e-6f));
        CHECK(near(sh.position, dm::v3(0, 0, -100), 1e-3f) && fabsf(sh.distance - 50.0f) < 1e-4f);
        hit.distance = NAN;
        CHECK(frame_hit_to_sim(frame, body.transform.pos, hit).flags == 0);
    });
    return glue::result();
}
