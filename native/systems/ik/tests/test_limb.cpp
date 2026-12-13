// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Two-bone limb goals: reach, pole side, stretch, soft IK, blending, rotation, bad input.
#include <initializer_list>

#include "tests/ik_test.hpp"

using namespace ik_test;

namespace {

void test_reach_and_lengths(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    Frame fr(lib, hum);
    const float upper = dist(hum.at(kUpperArmR), hum.at(kLowerArmR));
    const float lower = dist(hum.at(kLowerArmR), hum.at(kHandR));
    const ages_vec3 target = hum.pos(0.30f, 1.20f, 0.30f);
    ages_ikx_goal& g = fr.add(AGES_IKX_GOAL_LIMB, kArmR);
    g.position = target;
    fr.solve();
    const float eps = hum.m(0.002f);
    CHECK(dist(fr.p(kHandR), target) < eps);
    CHECK(fabsf(dist(fr.p(kUpperArmR), fr.p(kLowerArmR)) - upper) < eps);
    CHECK(fabsf(dist(fr.p(kLowerArmR), fr.p(kHandR)) - lower) < eps);
    CHECK(fr.results[0].error < eps);
    CHECK((fr.results[0].flags & 1u) == 0);
    // Fingers travelled with the hand, rigidly.
    const ages_vec3 hand_to_tip = hum.at(kFingersR + 5) - hum.at(kHandR);
    CHECK(fabsf(dist(fr.p(kFingersR + 5), fr.p(kHandR)) - ages::dmath::length(hand_to_tip)) < eps);
    // Rotations stay unit.
    for (int b = 0; b < kBoneCount; ++b) {
        const ages_quat q = fr.pose[b].rot;
        CHECK(fabsf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w - 1.0f) < 1e-4f);
    }
}

void test_pole_side(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    const Space sp = lib.space();
    for (int side = 0; side < 2; ++side) {
        Frame fr(lib, hum);
        ages_ikx_goal& g = fr.add(AGES_IKX_GOAL_LIMB, kLegR);
        g.position = hum.at(kFootR) + sp.up() * hum.m(0.25f) + sp.forward() * hum.m(0.10f);
        g.flags = AGES_IKX_GF_POLE;
        const float s = side == 0 ? 1.0f : -1.0f;
        g.pole = hum.at(kCalfR) + sp.forward() * (hum.m(1.0f) * s);
        fr.solve();
        const float fwd = sp.component(fr.p(kCalfR) - fr.p(kThighR), AGES_AXIS_FORWARD);
        CHECK(fwd * s > 0.0f);
    }
}

void test_out_of_reach_and_stretch(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    const float total = dist(hum.at(kUpperArmR), hum.at(kLowerArmR)) + dist(hum.at(kLowerArmR), hum.at(kHandR));
    {
        Frame fr(lib, hum);
        ages_ikx_goal& g = fr.add(AGES_IKX_GOAL_LIMB, kArmR);
        g.position = hum.at(kUpperArmR) + lib.space().forward() * (total * 1.3f);
        fr.solve();
        CHECK((fr.results[0].flags & 1u) != 0);
        CHECK(fabsf(dist(fr.p(kUpperArmR), fr.p(kHandR)) - total) < hum.m(0.003f));  // fully straight
    }
    {
        Frame fr(lib, hum);
        ages_ikx_goal& g = fr.add(AGES_IKX_GOAL_LIMB, kArmR);
        g.position = hum.at(kUpperArmR) + lib.space().forward() * (total * 1.15f);
        g.flags = AGES_IKX_GF_STRETCH;
        g.max_stretch = 1.2f;
        g.stretch_start = 1.0f;
        fr.solve();
        const float reach = dist(fr.p(kUpperArmR), fr.p(kHandR));
        CHECK(reach > total * 1.02f && reach <= total * 1.2f + hum.m(0.003f));
        CHECK(fr.results[0].stretch > 1.0f);
    }
}

// An animation that keys only rotations leaves last frame's stretched bone positions in the pose. Solving on top of them
// frame after frame must not stretch the limb again each time.
void test_stretch_does_not_accumulate(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    const float total = dist(hum.at(kUpperArmR), hum.at(kLowerArmR)) + dist(hum.at(kLowerArmR), hum.at(kHandR));
    Frame fr(lib, hum);
    ages_ikx_goal& g = fr.add(AGES_IKX_GOAL_LIMB, kArmR);
    g.position = hum.at(kUpperArmR) + lib.space().forward() * (total * 1.5f);
    g.flags = AGES_IKX_GF_STRETCH;
    g.max_stretch = 1.12f;
    g.stretch_start = 1.0f;
    for (int frame = 0; frame < 30; ++frame) {
        fr.solve(0.016f);   // the pose is not reset: only the rotations would be re-keyed by an animation
        const float reach = dist(fr.p(kUpperArmR), fr.p(kHandR));
        CHECK(reach <= total * 1.12f + hum.m(0.003f));
        CHECK(reach == reach);
    }
}

void test_soft_ik(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    const float total = dist(hum.at(kUpperArmR), hum.at(kLowerArmR)) + dist(hum.at(kLowerArmR), hum.at(kHandR));
    const ages_vec3 target = hum.at(kUpperArmR) + lib.space().forward() * (total * 0.995f);
    float hard = 0.0f, soft = 0.0f;
    for (int pass = 0; pass < 2; ++pass) {
        Frame fr(lib, hum);
        ages_ikx_goal& g = fr.add(AGES_IKX_GOAL_LIMB, kArmR);
        g.position = target;
        g.soft_percent = pass == 0 ? 0.0f : 0.8f;
        fr.solve();
        (pass == 0 ? hard : soft) = dist(fr.p(kUpperArmR), fr.p(kHandR));
    }
    CHECK(hard > total * 0.99f);
    CHECK(soft < hard - total * 0.02f);  // the soft zone keeps the elbow from snapping straight
    CHECK(soft > total * 0.8f);
}

void test_blend_and_rotation(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    const ages_vec3 target = hum.pos(0.45f, 1.15f, 0.35f);
    Frame fr(lib, hum);
    ages_ikx_goal& g = fr.add(AGES_IKX_GOAL_LIMB, kArmR);
    g.position = target;
    g.weight = 0.5f;
    g.flags = AGES_IKX_GF_ROTATION;
    g.rotation = lib.space().heading_rotation(1.0f);
    g.rotation_weight = 1.0f;
    fr.solve();
    const ages_vec3 mid = (hum.at(kHandR) + target) * 0.5f;
    CHECK(dist(fr.p(kHandR), mid) < hum.m(0.004f));
    // Half way to a 1 rad heading turn: about 0.5 rad from the animated rotation.
    const float angle = ages::anim::quat_angle_between(fr.pose[kHandR].rot, ages::anim::quat_identity());
    CHECK(fabsf(angle - 0.5f) < 0.06f);
    // Weight 0 leaves the pose alone.
    Frame zero(lib, hum);
    ages_ikx_goal& z = zero.add(AGES_IKX_GOAL_LIMB, kArmR);
    z.position = target;
    z.weight = 0.0f;
    zero.solve();
    for (int b = 0; b < kBoneCount; ++b) CHECK(dist(zero.p(b), hum.at(b)) < hum.m(1e-4f));
}

void test_bad_input(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    Frame fr(lib, hum);
    ages_ikx_goal& g = fr.add(AGES_IKX_GOAL_LIMB, kArmR);
    g.position = {NAN, 0, 0};
    ages_ikx_goal& bad_index = fr.add(AGES_IKX_GOAL_LIMB, 7);
    bad_index.position = hum.pos(0, 1, 0);
    fr.add(AGES_IKX_GOAL_GRIP, 5);
    fr.solve();
    for (int b = 0; b < kBoneCount; ++b) CHECK(dist(fr.p(b), hum.at(b)) < hum.m(1e-5f));
    fr.pose[kHead].pos.x = NAN;  // a broken pose is left as it is
    ages_transform copy[kBoneCount];
    memcpy(copy, fr.pose, sizeof copy);
    ages_ikx_goal& ok = fr.add(AGES_IKX_GOAL_LIMB, kArmL);
    ok.position = hum.pos(-0.3f, 1.2f, 0.3f);
    fr.solve();
    CHECK(memcmp(copy, fr.pose, sizeof copy) == 0);
    CHECK(dist(fr.p(kHandL), hum.at(kHandL)) < hum.m(1e-5f));
}

}  // namespace

int main()
{
    for (const ages_space& s : {space_z_up_lh_cm(), space_y_up_lh_m(), space_y_up_rh_m()}) {
        test_reach_and_lengths(s);
        test_pole_side(s);
        test_out_of_reach_and_stretch(s);
        test_stretch_does_not_accumulate(s);
        test_soft_ik(s);
        test_blend_and_rotation(s);
        test_bad_input(s);
    }
    printf("ik limb: ok\n");
    return 0;
}
