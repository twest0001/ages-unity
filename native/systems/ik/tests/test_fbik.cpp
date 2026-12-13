// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Full-body solver (position based) and the aim solver.
#include <initializer_list>

#include "tests/ik_test.hpp"

using namespace ik_test;

namespace {

ages_ikx_goal& effector(Frame& fr, int bone, ages_vec3 target, float weight = 1.0f)
{
    ages_ikx_goal& g = fr.add(AGES_IKX_GOAL_FBIK, uint32_t(bone));
    g.position = target;
    g.weight = weight;
    return g;
}

void check_lengths(const Frame& fr, const Humanoid& hum, float tolerance)
{
    const int pairs[][2] = {{kPelvis, kSpine}, {kSpine, kChest}, {kChest, kNeck}, {kNeck, kHead},
                            {kUpperArmL, kLowerArmL}, {kLowerArmL, kHandL}, {kUpperArmR, kLowerArmR},
                            {kLowerArmR, kHandR}, {kThighL, kCalfL}, {kCalfL, kFootL}, {kThighR, kCalfR},
                            {kCalfR, kFootR}, {kChest, kUpperArmL}, {kChest, kUpperArmR}, {kPelvis, kThighL},
                            {kPelvis, kThighR}};
    for (const auto& p : pairs) {
        const float want = dist(hum.at(p[0]), hum.at(p[1]));
            CHECK(fabsf(dist(fr.p(p[0]), fr.p(p[1])) - want) < want * tolerance);
    }
}

void test_reach(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    const Space sp = lib.space();
    Frame fr(lib, hum);
    // The right hand reaches low and far forward, past what the arm alone can do; both feet stay put.
    const ages_vec3 hand_target = hum.pos(0.30f, 0.95f, 0.75f);
    effector(fr, kHandR, hand_target);
    effector(fr, kFootL, hum.at(kFootL));
    effector(fr, kFootR, hum.at(kFootR));
    fr.solve();
    const float eps = hum.m(0.012f);
    CHECK(dist(fr.p(kHandR), hand_target) < eps);
    CHECK(dist(fr.p(kFootL), hum.at(kFootL)) < eps);
    CHECK(dist(fr.p(kFootR), hum.at(kFootR)) < eps);
    // The body leaned: the chest moved toward the target and down.
    CHECK(sp.component(fr.p(kChest) - hum.at(kChest), AGES_AXIS_FORWARD) > hum.m(0.05f));
    CHECK(sp.vertical(fr.p(kPelvis) - hum.at(kPelvis)) < -hum.m(0.005f));
    check_lengths(fr, hum, 0.06f);
    // Knees did not fold backwards.
    CHECK(sp.component(fr.p(kCalfL) - fr.p(kThighL), AGES_AXIS_FORWARD) > 0.0f);
    CHECK(sp.component(fr.p(kCalfR) - fr.p(kThighR), AGES_AXIS_FORWARD) > 0.0f);
    CHECK(fr.results[0].error < eps);
    // Every rotation is a unit quaternion and every position finite.
    for (int b = 0; b < kBoneCount; ++b) {
        const ages_quat q = fr.pose[b].rot;
        CHECK(fabsf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w - 1.0f) < 1e-3f);
        CHECK(isfinite(fr.p(b).x) && isfinite(fr.p(b).y) && isfinite(fr.p(b).z));
    }
}

void test_two_hands_and_hips(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    Frame fr(lib, hum);
    effector(fr, kHandL, hum.pos(-0.25f, 1.55f, 0.45f));
    effector(fr, kHandR, hum.pos(0.25f, 1.55f, 0.45f));
    effector(fr, kPelvis, hum.pos(0.0f, 0.80f, 0.0f));  // crouch
    effector(fr, kFootL, hum.at(kFootL));
    effector(fr, kFootR, hum.at(kFootR));
    fr.solve();
    const float eps = hum.m(0.02f);
    CHECK(dist(fr.p(kHandL), hum.pos(-0.25f, 1.55f, 0.45f)) < eps);
    CHECK(dist(fr.p(kHandR), hum.pos(0.25f, 1.55f, 0.45f)) < eps);
    CHECK(dist(fr.p(kPelvis), hum.pos(0.0f, 0.80f, 0.0f)) < eps);
    CHECK(dist(fr.p(kFootL), hum.at(kFootL)) < eps);
    check_lengths(fr, hum, 0.06f);
}

void test_weights_and_rotation(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    {
        Frame fr(lib, hum);
        effector(fr, kHandR, hum.pos(0.3f, 1.0f, 0.5f), 0.0f);
        fr.solve();
        for (int b = 0; b < kBoneCount; ++b) CHECK(dist(fr.p(b), hum.at(b)) < hum.m(1e-4f));
    }
    {
        Frame fr(lib, hum);
        ages_ikx_goal& g = effector(fr, kHandR, hum.pos(0.55f, 1.35f, 0.25f));
        g.flags = AGES_IKX_GF_ROTATION;
        g.rotation = lib.space().heading_rotation(1.2f);
        g.rotation_weight = 1.0f;
        effector(fr, kFootL, hum.at(kFootL));
        effector(fr, kFootR, hum.at(kFootR));
        fr.solve();
        const float angle = ages::anim::quat_angle_between(fr.pose[kHandR].rot, g.rotation);
        CHECK(angle < 0.05f);
    }
}

void test_aim(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    const Space sp = lib.space();
    Frame fr(lib, hum);
    const ages_vec3 target = hum.at(kHead) + sp.right() * hum.m(2.0f) + sp.forward() * hum.m(2.0f);
    ages_ikx_goal& g = fr.add(AGES_IKX_GOAL_AIM, 0);
    g.position = target;
    fr.solve();
    const ages_vec3 aim = fr.pose[kHead].rot * sp.forward();
    const ages_vec3 want = ages::dmath::normalize(target - fr.p(kHead));
    CHECK(ages::dmath::dot(aim, want) > 0.99f);
    CHECK(fr.results[0].error < 0.1f);
    // The neck took part of the turn.
    CHECK(ages::anim::quat_angle_between(fr.pose[kNeck].rot, ages::anim::quat_identity()) > 0.1f);
    // Behind the head: limited to the maximum angle.
    Frame back(lib, hum);
    ages_ikx_goal& b = back.add(AGES_IKX_GOAL_AIM, 0);
    b.position = hum.at(kHead) - sp.forward() * hum.m(2.0f);
    back.solve();
    const float turned = ages::anim::quat_angle_between(back.pose[kHead].rot, ages::anim::quat_identity());
    CHECK(turned <= ages::anim::deg_to_rad(80.0f) * 1.01f);
    CHECK((back.results[0].flags & 1u) != 0);
}

void test_all_together(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    const Space sp = lib.space();
    Frame fr(lib, hum);
    // Feet on a step, a hand reaching, a hand on a rim, the head looking: one call.
    ages_ikx_goal& f0 = fr.add(AGES_IKX_GOAL_FOOT, 0);
    f0.position = sp.up() * hum.m(0.10f);
    f0.axis = sp.up();
    f0.flags = AGES_IKX_GF_GROUND;
    ages_ikx_goal& l = fr.add(AGES_IKX_GOAL_LIMB, kArmL);
    l.position = hum.pos(-0.25f, 1.25f, 0.35f);
    ages_ikx_goal& grip = fr.add(AGES_IKX_GOAL_GRIP, 1);
    grip.position = hum.pos(0.18f, 1.2f, 0.32f);
    grip.axis = sp.up();
    grip.radius = hum.m(0.02f);
    grip.curl = 1.0f;
    fr.add(AGES_IKX_GOAL_AIM, 0).position = hum.pos(0.0f, 1.5f, 3.0f);
    fr.solve(1.0f / 60.0f);
    CHECK(dist(fr.p(kHandL), hum.pos(-0.25f, 1.25f, 0.35f)) < hum.m(0.12f));  // the pelvis rose with the step
    CHECK(fr.results[2].error < hum.m(0.01f));
}

}  // namespace

int main()
{
    for (const ages_space& s : {space_z_up_lh_cm(), space_y_up_lh_m(), space_y_up_rh_m()}) {
        test_reach(s);
        test_two_hands_and_hips(s);
        test_weights_and_rotation(s);
        test_aim(s);
        test_all_together(s);
    }
    printf("ik fbik: ok\n");
    return 0;
}
