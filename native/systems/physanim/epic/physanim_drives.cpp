// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/PhysicsControl/Source/PhysicsControl/Public/PhysicsControlHelpers.h,
//   .../Private/RigidBodyWithControl.cpp
// Copyright Epic Games, Inc. All Rights Reserved.
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Drives and targets of controls. Changes: FVector/FPosQuat to ABI types, Chaos
// joint settings to ages_phys_joint_desc. UE's FPosQuat product is parent * child,
// the same order as compose() here.
#include "ages/core/dmath.hpp"
#include "ages/epic/ages_physanim_epic.h"

namespace ages::physanim::epic {
namespace {

namespace dm = ages::dmath;

ages_transform identity()
{
    ages_transform t = {};
    t.rot = dm::quat_identity();
    t.scale = dm::v3(1.0f, 1.0f, 1.0f);
    return t;
}
ages_transform compose(const ages_transform& a, const ages_transform& b)
{
    ages_transform out = identity();
    out.rot = dm::quat_normalize(dm::quat_mul(a.rot, b.rot));
    out.pos = dm::add(a.pos, dm::quat_rotate(a.rot, b.pos));
    return out;
}
ages_transform inverse(const ages_transform& a)
{
    ages_transform out = identity();
    out.rot = dm::quat_conjugate(a.rot);
    out.pos = dm::scale(dm::quat_rotate(out.rot, a.pos), -1.0f);
    return out;
}
float max0(float v) { return v > 0.0f ? v : 0.0f; }

// Shortest-arc rotation vector (axis * angle) of a unit quaternion.
ages_vec3 rotation_vector(ages_quat q)
{
    if (q.w < 0.0f) q = ages_quat{-q.x, -q.y, -q.z, -q.w};
    const ages_vec3 v = dm::v3(q.x, q.y, q.z);
    const float s = dm::length(v);
    if (s < 1e-8f) return dm::scale(v, 2.0f);
    return dm::scale(v, 2.0f * dm::atan2(s, q.w) / s);
}

// One axis of a linear spring; a max-force multiplier <= 0 switches it off.
void linear_axis(float strength, float ratio, float extra, float max_multiplier, float* stiffness, float* damping)
{
    strength_to_spring(strength, ratio, extra, stiffness, damping);
    if (max_multiplier <= 0.0f) *stiffness = *damping = 0.0f;
}

}  // namespace

void strength_to_spring(float strength, float damping_ratio, float extra_damping, float* out_stiffness,
                        float* out_damping)
{
    const float frequency = max0(strength) * dm::kTwoPi;
    *out_stiffness = frequency * frequency;
    *out_damping = extra_damping + 2.0f * damping_ratio * frequency;
}

void spring_to_strength(float stiffness, float damping, float* out_strength, float* out_damping_ratio,
                        float* out_extra_damping)
{
    const float frequency = dm::sqrt(max0(stiffness));
    *out_strength = frequency / dm::kTwoPi;
    *out_damping_ratio = 1.0f;
    const float implied = 2.0f * frequency;
    if (implied < damping) {
        *out_extra_damping = damping - implied;
    } else if (frequency > 0.0f) {
        *out_extra_damping = 0.0f;
        *out_damping_ratio = damping / (2.0f * frequency);
    } else {
        *out_extra_damping = damping;
    }
}

bool drive_params(const ages_physanim_control_data& d, const ages_physanim_multiplier& m, DriveParams* out)
{
    DriveParams p = {};
    p.angular_max_torque = d.max_torque * m.max_torque;
    p.linear_max_force = dm::scale(m.max_force, d.max_force);
    strength_to_spring(d.angular_strength * m.angular_strength, d.angular_damping_ratio * m.angular_damping_ratio,
                       d.angular_extra_damping * m.angular_extra_damping, &p.angular_stiffness, &p.angular_damping);
    if (m.max_torque <= 0.0f) p.angular_stiffness = p.angular_damping = 0.0f;
    // Component-wise over the control's parent frame.
    // AGES-AXIS-OK: the same call for each of x, y and z
    linear_axis(d.linear_strength * m.linear_strength.x, d.linear_damping_ratio * m.linear_damping_ratio.x,
                d.linear_extra_damping * m.linear_extra_damping.x, m.max_force.x, &p.linear_stiffness.x,
                &p.linear_damping.x);
    linear_axis(d.linear_strength * m.linear_strength.y, d.linear_damping_ratio * m.linear_damping_ratio.y,
                d.linear_extra_damping * m.linear_extra_damping.y, m.max_force.y, &p.linear_stiffness.y,
                &p.linear_damping.y);
    linear_axis(d.linear_strength * m.linear_strength.z, d.linear_damping_ratio * m.linear_damping_ratio.z,
                d.linear_extra_damping * m.linear_extra_damping.z, m.max_force.z, &p.linear_stiffness.z,
                &p.linear_damping.z);  // AGES-AXIS-OK: third component of three
    *out = p;
    const bool angular = p.angular_stiffness + p.angular_damping > 0.0f;
    const bool linear = p.linear_stiffness.x + p.linear_damping.x > 0.0f ||
                        p.linear_stiffness.y + p.linear_damping.y > 0.0f ||
                        p.linear_stiffness.z + p.linear_damping.z > 0.0f;
    return angular || linear;
}

void fill_drive(const ages_physanim_control_data& data, const DriveParams& p, bool active, ages_phys_joint_desc* desc)
{
    uint32_t f = desc->flags;
    f |= AGES_PHYS_JOINT_LIN_POS_DRIVE_X | AGES_PHYS_JOINT_LIN_POS_DRIVE_Y | AGES_PHYS_JOINT_LIN_POS_DRIVE_Z |
         AGES_PHYS_JOINT_LIN_VEL_DRIVE_X | AGES_PHYS_JOINT_LIN_VEL_DRIVE_Y | AGES_PHYS_JOINT_LIN_VEL_DRIVE_Z |
         AGES_PHYS_JOINT_ANG_SLERP_POS | AGES_PHYS_JOINT_ANG_SLERP_VEL;
    f &= ~(AGES_PHYS_JOINT_LIN_DRIVE_ACCEL | AGES_PHYS_JOINT_ANG_DRIVE_ACCEL | AGES_PHYS_JOINT_COLLISION |
           AGES_PHYS_JOINT_DISABLED);
    if (data.flags & AGES_PHYSANIM_CONTROL_ACCELERATION)
        f |= AGES_PHYS_JOINT_LIN_DRIVE_ACCEL | AGES_PHYS_JOINT_ANG_DRIVE_ACCEL;
    if (!(data.flags & AGES_PHYSANIM_CONTROL_DISABLE_COLLISION)) f |= AGES_PHYS_JOINT_COLLISION;
    if (!active) f |= AGES_PHYS_JOINT_DISABLED;
    desc->flags = f;
    desc->parent_inv_mass_scale = (data.flags & AGES_PHYSANIM_CONTROL_CHILD_ONLY) ? 0.0f : 1.0f;
    desc->linear_drive_stiffness = p.linear_stiffness;
    desc->linear_drive_damping = p.linear_damping;
    desc->linear_drive_max_force = p.linear_max_force;
    // (twist, swing, slerp); the phys solver reads the slerp values from every element.
    desc->angular_drive_stiffness = dm::v3(p.angular_stiffness, p.angular_stiffness, p.angular_stiffness);
    desc->angular_drive_damping = dm::v3(p.angular_damping, p.angular_damping, p.angular_damping);
    desc->angular_drive_max_torque = dm::v3(p.angular_max_torque, p.angular_max_torque, p.angular_max_torque);
}

void init_control_joint(const ages_vec3& control_point, ages_phys_joint_desc* desc)
{
    for (int i = 0; i < 3; ++i) desc->linear_motion[i] = desc->angular_motion[i] = AGES_PHYS_MOTION_FREE;
    // COLLISION is set: a joint without it would stop the two bodies colliding.
    desc->flags = AGES_PHYS_JOINT_LINEAR_SOLVER | AGES_PHYS_JOINT_COLLISION | AGES_PHYS_JOINT_DISABLED;
    desc->frame0 = identity();
    desc->frame0.pos = control_point;
    desc->frame1 = identity();
    desc->stiffness = 1.0f;
    desc->parent_inv_mass_scale = 1.0f;
    desc->angular_drive_position = dm::quat_identity();
}

ages_transform animation_target(const ages_transform* parent_body_target, const ages_transform& frame1,
                                const ages_transform& child_body_target, const ages_transform& frame0)
{
    const ages_transform child = compose(child_body_target, frame0);
    if (!parent_body_target) return child;
    return compose(inverse(compose(*parent_body_target, frame1)), child);
}

ages_transform compose_target(const ages_transform& animation, const ages_vec3& position, const ages_quat& orientation)
{
    ages_transform explicit_target = identity();
    explicit_target.pos = position;
    explicit_target.rot = orientation;
    return compose(animation, explicit_target);
}

void target_velocity(const ages_transform& previous, const ages_transform& current, float dt, float linear_multiplier,
                     float angular_multiplier, ages_vec3* out_linear, ages_vec3* out_angular)
{
    *out_linear = *out_angular = dm::v3(0.0f, 0.0f, 0.0f);
    if (!(dt > 0.0f)) return;
    if (linear_multiplier != 0.0f)
        *out_linear = dm::scale(dm::sub(current.pos, previous.pos), linear_multiplier / dt);
    if (angular_multiplier != 0.0f)
        *out_angular = dm::scale(rotation_vector(dm::quat_mul(current.rot, dm::quat_conjugate(previous.rot))),
                                 angular_multiplier / dt);
}

ages_transform kinematic_target(int32_t target_space, const ages_transform& target, const ages_transform& bone_sim,
                                const ages_transform& component_world, const ages_transform& sim_to_world)
{
    const ages_transform world_to_sim = inverse(sim_to_world);
    switch (target_space) {
    case AGES_PHYSANIM_TARGET_WORLD:
        return compose(world_to_sim, target);
    case AGES_PHYSANIM_TARGET_COMPONENT:
        return compose(world_to_sim, compose(component_world, target));
    case AGES_PHYSANIM_TARGET_OFFSET_IN_BONE:
        return compose(bone_sim, target);
    case AGES_PHYSANIM_TARGET_OFFSET_IN_WORLD: {
        ages_transform world = compose(sim_to_world, bone_sim);
        world.pos = dm::add(world.pos, target.pos);
        world.rot = dm::quat_normalize(dm::quat_mul(target.rot, world.rot));
        return compose(world_to_sim, world);
    }
    case AGES_PHYSANIM_TARGET_OFFSET_IN_COMPONENT: {
        ages_transform local = compose(inverse(component_world), compose(sim_to_world, bone_sim));
        local.pos = dm::add(local.pos, target.pos);
        local.rot = dm::quat_normalize(dm::quat_mul(target.rot, local.rot));
        return compose(world_to_sim, compose(component_world, local));
    }
    default:
        return bone_sim;
    }
}

}  // namespace ages::physanim::epic
