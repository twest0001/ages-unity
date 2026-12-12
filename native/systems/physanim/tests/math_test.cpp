// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The ported maths (epic/) against closed forms: spring conversion, target
// velocities, the moving simulation space and the pose blend.
#include <string.h>

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_physanim_epic.h"
#include "physanim_rig.hpp"

using namespace ages::physanim;
using rig::xform;

namespace {

namespace dm = ages::dmath;

const ages_vec3 kUp = {0, 1, 0}, kForward = {0, 0, 1};

void check_vec(ages_vec3 a, ages_vec3 b, float tolerance)
{
    CHECK_NEAR(a.x, b.x, tolerance);
    CHECK_NEAR(a.y, b.y, tolerance);
    CHECK_NEAR(a.z, b.z, tolerance);
}

void springs()
{
    float k = 0, c = 0;
    epic::strength_to_spring(1.0f, 1.0f, 3.0f, &k, &c);
    CHECK_NEAR(k, dm::kTwoPi * dm::kTwoPi, 1e-3);
    CHECK_NEAR(c, 3.0f + 2.0f * dm::kTwoPi, 1e-4);
    epic::strength_to_spring(-5.0f, 1.0f, 0.0f, &k, &c);
    CHECK(k == 0.0f && c == 0.0f);

    float strength = 0, ratio = 0, extra = 0;
    epic::strength_to_spring(2.0f, 1.0f, 3.0f, &k, &c);
    epic::spring_to_strength(k, c, &strength, &ratio, &extra);
    CHECK_NEAR(strength, 2.0f, 1e-4);
    CHECK_NEAR(ratio, 1.0f, 1e-4);
    CHECK_NEAR(extra, 3.0f, 1e-3);
}

void target_velocities()
{
    const ages_transform from = xform(rig::v3(1, 2, 3));
    ages_transform to = xform(rig::v3(1.5f, 2, 3), dm::quat_axis_angle(kUp, 0.3f));
    ages_vec3 linear, angular;
    epic::target_velocity(from, to, 0.1f, 1.0f, 1.0f, &linear, &angular);
    check_vec(linear, rig::v3(5, 0, 0), 1e-4f);
    check_vec(angular, rig::v3(0, 3, 0), 1e-3f);
    // The same rotation written with the other sign takes the same short way.
    to.rot = ages_quat{-to.rot.x, -to.rot.y, -to.rot.z, -to.rot.w};
    epic::target_velocity(from, to, 0.1f, 1.0f, 2.0f, &linear, &angular);
    check_vec(angular, rig::v3(0, 6, 0), 1e-3f);
    epic::target_velocity(from, to, 0.0f, 1.0f, 1.0f, &linear, &angular);
    check_vec(linear, rig::v3(0, 0, 0), 0.0f);
    check_vec(angular, rig::v3(0, 0, 0), 0.0f);
}

ages_physanim_space_settings plain_settings()
{
    ages_physanim_space_settings s = {};
    s.world_alpha = s.velocity_scale_up = s.damping_alpha = 1.0f;
    s.max_linear_velocity = s.max_linear_acceleration = 1e6f;
    s.max_angular_velocity = s.max_angular_acceleration = 1e6f;
    s.linear_acceleration_alpha = s.coriolis_alpha = s.centrifugal_alpha = s.euler_alpha = 1.0f;
    s.angular_acceleration_alpha = s.linear_velocity_alpha = s.angular_velocity_alpha = 1.0f;
    return s;
}

void moving_space()
{
    const ages_physanim_space_settings settings = plain_settings();
    const float dt = 0.1f;
    epic::SpaceMotionState state = {};
    epic::space_motion_init(&state, xform(rig::v3(0, 0, 0)));
    epic::SpaceMotion motion = {};
    // From rest to 2 units a second, then steady.
    epic::space_motion_update(&state, settings, kUp, xform(rig::v3(0.2f, 0, 0)), dt, &motion);
    check_vec(motion.linear_velocity, rig::v3(2, 0, 0), 1e-4f);
    check_vec(motion.linear_acceleration, rig::v3(20, 0, 0), 1e-3f);
    epic::space_motion_update(&state, settings, kUp, xform(rig::v3(0.4f, 0, 0)), dt, &motion);
    check_vec(motion.linear_acceleration, rig::v3(0, 0, 0), 1e-3f);

    ages_vec3 linear, angular;
    // A frame accelerating forward pushes a body back.
    motion = epic::SpaceMotion{};
    motion.linear_acceleration = rig::v3(0, 0, 4);
    epic::space_body_acceleration(motion, settings, rig::v3(0, 0, 0), rig::v3(0, 0, 0), 0, 0, &linear, &angular);
    check_vec(linear, rig::v3(0, 0, -4), 1e-5f);
    // A turning frame throws a body outward, whatever the handedness.
    motion = epic::SpaceMotion{};
    motion.angular_velocity = rig::v3(0, 3, 0);
    epic::space_body_acceleration(motion, settings, rig::v3(2, 0, 0), rig::v3(0, 0, 0), 0, 0, &linear, &angular);
    check_vec(linear, rig::v3(18, 0, 0), 1e-4f);
}

void blends()
{
    // A chain straight up; bodies on bones 1 and 2.
    const int32_t parents[3] = {-1, 0, 1};
    const int32_t body_of_bone[3] = {-1, 0, 1};
    const ages_transform anim[3] = {xform(rig::v3(0, 0, 0)), xform(rig::v3(0, 1, 0)), xform(rig::v3(0, 2, 0))};
    // The bodies have swung a quarter turn at bone 1 and kept bone 2 straight.
    const ages_quat turn = dm::quat_axis_angle(kForward, 0.5f * dm::kPi);
    const ages_vec3 child = dm::add(anim[1].pos, dm::quat_rotate(turn, kUp));
    const ages_transform bodies[2] = {xform(anim[1].pos, turn), xform(child, turn)};
    ages_transform scratch[3], out[3];

    const float none[2] = {0, 0};
    epic::blend_pose(parents, 3, anim, body_of_bone, bodies, none, scratch, out);
    CHECK(memcmp(out, anim, sizeof(anim)) == 0);

    const float full[2] = {1, 1};
    epic::blend_pose(parents, 3, anim, body_of_bone, bodies, full, scratch, out);
    check_vec(out[1].pos, bodies[0].pos, 1e-5f);
    check_vec(out[2].pos, bodies[1].pos, 1e-5f);

    // A partial parent turns part of the way and the child stays on the joint.
    const float partial[2] = {0.5f, 1};
    epic::blend_pose(parents, 3, anim, body_of_bone, bodies, partial, scratch, out);
    CHECK_NEAR(dm::distance(out[2].pos, out[1].pos), 1.0f, 1e-5);
    const ages_vec3 expected = dm::add(out[1].pos, dm::quat_rotate(out[1].rot, kUp));
    check_vec(out[2].pos, expected, 1e-5f);
    CHECK(out[2].pos.x != anim[2].pos.x);

    // out may alias the animated pose.
    ages_transform in_place[3];
    memcpy(in_place, anim, sizeof(anim));
    epic::blend_pose(parents, 3, in_place, body_of_bone, bodies, partial, scratch, in_place);
    check_vec(in_place[2].pos, out[2].pos, 1e-6f);
}

}  // namespace

int main()
{
    springs();
    target_velocities();
    moving_space();
    blends();
    printf("AGES-PASS physanim math\n");
    return 0;
}
