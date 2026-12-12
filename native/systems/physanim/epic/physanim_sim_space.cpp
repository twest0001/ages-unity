// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AnimGraphRuntime/Private/BoneControllers/RigidBodyNodeShared.cpp,
//   Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/Evolution/PBDMinEvolution.cpp,
//   Engine/Plugins/Animation/PhysicsControl/Source/PhysicsControl/Private/RigidBodyWithControl.cpp
// Copyright Epic Games, Inc. All Rights Reserved.
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// The moving simulation space and the gravity multiplier. Changes: Z up replaced
// by `up`; angular velocity from the exact rotation vector; the solver's frame
// terms are returned as accelerations, and the drag toward the frame's velocity
// (TargetV/TargetW) as damping rate times that velocity, because phys applies the
// damping itself.
#include "ages/core/dmath.hpp"
#include "ages/epic/ages_physanim_epic.h"

namespace ages::physanim::epic {
namespace {

namespace dm = ages::dmath;

ages_vec3 angular_velocity(const ages_quat& from, const ages_quat& to, float dt)
{
    ages_quat d = dm::quat_mul(to, dm::quat_conjugate(from));
    if (d.w < 0.0f) d = ages_quat{-d.x, -d.y, -d.z, -d.w};
    const ages_vec3 v = dm::v3(d.x, d.y, d.z);
    const float s = dm::length(v);
    const float k = s < 1e-8f ? 2.0f : 2.0f * dm::atan2(s, d.w) / s;
    return dm::scale(v, k / dt);
}

ages_vec3 clamped(const ages_vec3& v, float max_size)
{
    const float l = dm::length(v);
    return l > max_size && l > 0.0f ? dm::scale(v, max_size / l) : v;
}

ages_vec3 scale_up(const ages_vec3& v, const ages_vec3& up, float s)
{
    return dm::add(v, dm::scale(up, dm::dot(v, up) * (s - 1.0f)));
}

}  // namespace

void space_motion_init(SpaceMotionState* state, const ages_transform& sim_to_world)
{
    state->previous = sim_to_world;
    state->previous_previous = sim_to_world;
    state->previous_dt = 1.0f / 30.0f;
    state->valid = 1;
}

void space_motion_update(SpaceMotionState* state, const ages_physanim_space_settings& settings, const ages_vec3& up,
                         const ages_transform& sim_to_world, float dt, SpaceMotion* out)
{
    *out = SpaceMotion{};
    if (!state->valid) {
        space_motion_init(state, sim_to_world);
        return;
    }
    if (settings.world_alpha == 0.0f || !(dt > 1e-8f)) return;

    const ages_vec3 previous_velocity = dm::scale(
        dm::sub(state->previous.pos, state->previous_previous.pos), 1.0f / state->previous_dt);
    ages_vec3 velocity = dm::scale(dm::sub(sim_to_world.pos, state->previous.pos), 1.0f / dt);
    ages_vec3 acceleration = dm::scale(dm::sub(velocity, previous_velocity), 1.0f / dt);
    const ages_vec3 previous_spin =
        angular_velocity(state->previous_previous.rot, state->previous.rot, state->previous_dt);
    ages_vec3 spin = angular_velocity(state->previous.rot, sim_to_world.rot, dt);
    const ages_vec3 spin_rate = dm::scale(dm::sub(spin, previous_spin), 1.0f / dt);

    velocity = scale_up(velocity, up, settings.velocity_scale_up);
    acceleration = scale_up(acceleration, up, settings.velocity_scale_up);
    velocity = dm::add(clamped(velocity, settings.max_linear_velocity), settings.external_linear_velocity);
    spin = dm::add(clamped(spin, settings.max_angular_velocity), settings.external_angular_velocity);
    acceleration = clamped(acceleration, settings.max_linear_acceleration);
    const ages_vec3 angular = clamped(spin_rate, settings.max_angular_acceleration);

    const ages_quat to_sim = dm::quat_conjugate(sim_to_world.rot);
    const float a = settings.world_alpha;
    out->linear_velocity = dm::scale(dm::quat_rotate(to_sim, velocity), a);
    out->angular_velocity = dm::scale(dm::quat_rotate(to_sim, spin), a);
    out->linear_acceleration = dm::scale(dm::quat_rotate(to_sim, acceleration), a);
    out->angular_acceleration = dm::scale(dm::quat_rotate(to_sim, angular), a);

    state->previous_previous = state->previous;
    state->previous = sim_to_world;
    state->previous_dt = dt;
}

void space_body_acceleration(const SpaceMotion& motion, const ages_physanim_space_settings& s, const ages_vec3& position,
                             const ages_vec3& velocity, float linear_damping, float angular_damping,
                             ages_vec3* out_linear, ages_vec3* out_angular)
{
    const ages_vec3 wxr = dm::cross(motion.angular_velocity, position);
    const ages_vec3 coriolis = dm::scale(dm::cross(motion.angular_velocity, velocity), 2.0f * s.coriolis_alpha);
    const ages_vec3 centrifugal = dm::scale(dm::cross(motion.angular_velocity, wxr), s.centrifugal_alpha);
    const ages_vec3 euler = dm::scale(dm::cross(motion.angular_acceleration, position), s.euler_alpha);
    const ages_vec3 linear = dm::scale(motion.linear_acceleration, s.linear_acceleration_alpha);
    const ages_vec3 drag = dm::mul(s.external_linear_drag, dm::add(velocity, dm::add(motion.linear_velocity, wxr)));

    ages_vec3 total = dm::add(linear, dm::add(drag, dm::add(coriolis, dm::add(centrifugal, euler))));
    total = dm::add(total, dm::scale(motion.linear_velocity, linear_damping * s.damping_alpha * s.linear_velocity_alpha));
    *out_linear = dm::scale(total, -1.0f);

    ages_vec3 angular = dm::scale(motion.angular_acceleration, s.angular_acceleration_alpha);
    angular = dm::add(angular, dm::scale(motion.angular_velocity,
                                         angular_damping * s.damping_alpha * s.angular_velocity_alpha));
    *out_angular = dm::scale(angular, -1.0f);
}

ages_vec3 gravity_multiplier_acceleration(const ages_vec3& gravity, float multiplier)
{
    return dm::scale(gravity, multiplier - 1.0f);
}

}  // namespace ages::physanim::epic
