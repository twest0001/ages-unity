// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Foot placement on slopes and steps: planted soles on the ground, pelvis follows, lifted feet stay lifted.
#include <initializer_list>

#include "tests/ik_test.hpp"

using namespace ik_test;

namespace {

float sole(const Frame& fr, const Humanoid& hum, int foot_bone)
{
    return hum.sp.vertical(fr.p(foot_bone)) - hum.sp.vertical(hum.at(foot_bone));  // rise since the reference pose
}

void foot_goal(Frame& fr, const Humanoid& hum, int foot, float ground_height, ages_vec3 normal)
{
    ages_ikx_goal& g = fr.add(AGES_IKX_GOAL_FOOT, foot);
    g.position = hum.sp.up() * ground_height;
    g.axis = normal;
    g.flags = AGES_IKX_GF_GROUND;
}

void test_step(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    const Space sp = lib.space();
    Frame fr(lib, hum);
    // Left foot on a 15 cm step, right foot 10 cm down.
    foot_goal(fr, hum, 0, hum.m(0.15f), sp.up());
    foot_goal(fr, hum, 1, hum.m(-0.10f), sp.up());
    fr.solve();
    const float eps = hum.m(0.004f);
    CHECK(fabsf(sole(fr, hum, kFootL) - hum.m(0.15f)) < eps);
    CHECK(fabsf(sole(fr, hum, kFootR) - hum.m(-0.10f)) < eps);
    // The pelvis settles at the lowest planted foot.
    CHECK(fabsf(sp.vertical(fr.p(kPelvis) - hum.at(kPelvis)) - hum.m(-0.10f)) < eps);
    CHECK(fabsf(fr.results[0].aux - hum.m(-0.10f)) < eps);
    // Leg lengths hold (a few percent of stretch is allowed).
    for (int leg : {kThighL, kThighR}) {
        const float upper = dist(hum.at(leg), hum.at(leg + 1)), lower = dist(hum.at(leg + 1), hum.at(leg + 2));
        CHECK(fabsf(dist(fr.p(leg), fr.p(leg + 1)) - upper) < upper * 0.05f);
        CHECK(fabsf(dist(fr.p(leg + 1), fr.p(leg + 2)) - lower) < lower * 0.05f);
        // Knees still bend forward.
        CHECK(sp.component(fr.p(leg + 1) - fr.p(leg), AGES_AXIS_FORWARD) > -hum.m(0.01f));
    }
    // The head came down with the pelvis; the arms did not detach.
    CHECK(fabsf(sp.vertical(fr.p(kHead) - hum.at(kHead)) - hum.m(-0.10f)) < eps);
}

void test_slope(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    const Space sp = lib.space();
    Frame fr(lib, hum);
    const float tilt = 20.0f * ages::anim::kPi / 180.0f;
    // A slope rising toward forward: ground height depends on how far forward the foot is.
    const ages_vec3 normal = sp.up() * ages::dmath::cos(tilt) - sp.forward() * ages::dmath::sin(tilt);
    const float rise = ages::dmath::sin(tilt) / ages::dmath::cos(tilt);
    foot_goal(fr, hum, 0, hum.m(0.12f) * rise, normal);
    foot_goal(fr, hum, 1, hum.m(-0.12f) * rise, normal);
    fr.solve();
    // The sole's up axis (the foot bone's own up) leans toward the normal.
    const ages_vec3 foot_up = fr.pose[kFootL].rot * sp.up();
    const float angle = acosf(fminf(1.0f, ages::dmath::dot(foot_up, normal)));
    CHECK(angle < 0.02f);
    CHECK(fr.results[0].error < hum.m(0.005f));
    // A wall is not ground: the foot is not tilted onto it.
    Frame wall(lib, hum);
    foot_goal(wall, hum, 0, 0.0f, sp.right());
    wall.solve();
    CHECK(dist(wall.p(kFootL), hum.at(kFootL)) < hum.m(0.002f));
}

void test_lifted_foot_and_clearance(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    const Space sp = lib.space();
    Frame fr(lib, hum);
    // The right foot is mid-swing, 30 cm up, over ground that is 10 cm up: unchanged.
    fr.pose[kFootR].pos = fr.pose[kFootR].pos + sp.up() * hum.m(0.30f);
    fr.pose[kToeR].pos = fr.pose[kToeR].pos + sp.up() * hum.m(0.30f);
    fr.pose[kCalfR].pos = fr.pose[kCalfR].pos + sp.up() * hum.m(0.15f);
    const ages_vec3 before = fr.p(kFootR);
    foot_goal(fr, hum, 0, 0.0f, sp.up());
    foot_goal(fr, hum, 1, hum.m(0.10f), sp.up());
    fr.solve();
    CHECK(dist(fr.p(kFootR), before) < hum.m(0.01f));
    CHECK(fabsf(fr.results[0].aux) < hum.m(0.005f));  // pelvis only follows the planted foot
    // A foot that would end below the ground is pushed up to it.
    Frame low(lib, hum);
    low.pose[kFootL].pos = low.pose[kFootL].pos + sp.up() * hum.m(0.08f);
    foot_goal(low, hum, 0, hum.m(0.20f), sp.up());
    low.solve();
    CHECK(sp.vertical(low.p(kFootL)) - sp.vertical(hum.at(kFootL)) >= hum.m(0.20f) - hum.m(0.006f));
}

void test_smoothing_converges(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    const Space sp = lib.space();
    Frame fr(lib, hum);
    float last_pelvis = 0.0f;
    for (int i = 0; i < 120; ++i) {
        fr.reset_pose(hum);
        fr.goal_count = 0;
        foot_goal(fr, hum, 0, hum.m(-0.12f), sp.up());
        foot_goal(fr, hum, 1, hum.m(-0.12f), sp.up());
        fr.solve(i == 0 ? 0.0f : 1.0f / 60.0f);
        const float pelvis = sp.vertical(fr.p(kPelvis) - hum.at(kPelvis));
        if (i > 0) CHECK(pelvis <= last_pelvis + 1e-6f / sp.meters_per_unit());  // sinks monotonically
        last_pelvis = pelvis;
    }
    CHECK(fabsf(last_pelvis - hum.m(-0.12f)) < hum.m(0.005f));
    // Reset forgets the history.
    CHECK(lib.api->character_reset(lib.ctx, fr.h) == AGES_OK);
}

}  // namespace

int main()
{
    for (const ages_space& s : {space_z_up_lh_cm(), space_y_up_lh_m(), space_y_up_rh_m()}) {
        test_step(s);
        test_slope(s);
        test_lifted_foot_and_clearance(s);
        test_smoothing_converges(s);
    }
    printf("ik feet: ok\n");
    return 0;
}
