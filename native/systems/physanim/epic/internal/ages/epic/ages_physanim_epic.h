// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/PhysicsControl/Source/PhysicsControl/{Public/PhysicsControlHelpers.h,
//   Public/PhysicsControlData.h, Private/RigidBodyWithControl.cpp};
//   Engine/Source/Runtime/AnimGraphRuntime/Private/BoneControllers/RigidBodyNodeShared.cpp;
//   Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/Evolution/PBDMinEvolution.cpp;
//   Engine/Source/Runtime/Engine/Private/PhysicsEngine/PhysAnim.cpp
// Copyright Epic Games, Inc. All Rights Reserved.
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Internal contract between our plugin code (src/, track A) and the ported maths
// (epic/, track B). C++17. Not part of the ABI and not bound by the generator.
//
// Conventions: transforms are ages_transform used as RIGID transforms (scale
// ignored, treated as 1) unless stated. compose(parent, child_local) = parent *
// child_local. No axis or unit is assumed: up comes from ages_space, and unit
// dependent constants are scaled by meters_per_unit by the caller.
// Every function is pure (no allocation, no globals), so all of them are RANGE-safe.
#pragma once

#include "ages/ages_physanim.h"

namespace ages::physanim::epic {

// ---- drives (PhysicsControlHelpers, RigidBodyWithControl) -------------------

// k = (2 pi max(strength,0))^2; c = extra_damping + 2 damping_ratio (2 pi strength).
void strength_to_spring(float strength, float damping_ratio, float extra_damping, float* out_stiffness, float* out_damping);
// Inverse, putting damping into the ratio up to 1 and the rest into extra damping.
void spring_to_strength(float stiffness, float damping, float* out_strength, float* out_damping_ratio, float* out_extra_damping);

struct DriveParams {
    ages_vec3 linear_stiffness, linear_damping, linear_max_force;
    float angular_stiffness, angular_damping, angular_max_torque;
};

// Data times multiplier. A max-force/torque multiplier <= 0 zeroes that spring
// and damper. Returns false when the drive does nothing (disable the joint).
bool drive_params(const ages_physanim_control_data& data, const ages_physanim_multiplier& multiplier, DriveParams* out);

// Write drive fields and drive flags (linear x/y/z, angular slerp, force or
// acceleration mode, collision, parent inverse mass scale, disabled) into a
// control joint's desc. Other fields are left alone.
void fill_drive(const ages_physanim_control_data& data, const DriveParams& params, bool active, ages_phys_joint_desc* desc);

// A control joint before any drive: all motion free, LINEAR_SOLVER, no mass
// conditioning, disabled; frame0 at the control point, frame1 identity.
void init_control_joint(const ages_vec3& control_point, ages_phys_joint_desc* desc);

// ---- targets ----------------------------------------------------------------

// Drive target of frame0 relative to frame1 from the animated pose:
// (parent_body_target * frame1)^-1 * (child_body_target * frame0). Pass null
// parent for a world-space control (result = child_body_target * frame0).
ages_transform animation_target(const ages_transform* parent_body_target, const ages_transform& frame1,
                                const ages_transform& child_body_target, const ages_transform& frame0);

// Explicit target composed on top of the animation target (anim * explicit).
ages_transform compose_target(const ages_transform& animation, const ages_vec3& position, const ages_quat& orientation);

// Finite differences over dt, shortest arc. dt <= 0 gives zero (first frame or
// a missed frame). Results are already scaled by the multipliers.
void target_velocity(const ages_transform& previous, const ages_transform& current, float dt,
                     float linear_multiplier, float angular_multiplier,
                     ages_vec3* out_linear, ages_vec3* out_angular);

// Kinematic body target in SIM space for AGES_PHYSANIM_TARGET_* (all spaces).
// sim_to_world is identity in world mode.
ages_transform kinematic_target(int32_t target_space, const ages_transform& target, const ages_transform& bone_sim,
                                const ages_transform& component_world, const ages_transform& sim_to_world);

// ---- moving simulation space (RigidBodyNodeShared, PBDMinEvolution) ---------

struct SpaceMotionState {
    ages_transform previous;          // sim_to_world, one frame ago
    ages_transform previous_previous; // two frames ago
    float previous_dt;
    uint32_t valid;                   // 0: initialise on the next update
};

struct SpaceMotion { ages_vec3 linear_velocity, angular_velocity, linear_acceleration, angular_acceleration; }; // SIM space

// previous = previous_previous = sim_to_world, previous_dt = 1/30 (teleport, reset).
void space_motion_init(SpaceMotionState* state, const ages_transform& sim_to_world);

// World-space finite differences of the frame, up component scaled, clamped,
// externals added, rotated into SIM space, scaled by world_alpha; then advances
// the state. world_alpha 0 or dt ~ 0 gives zero and leaves the state alone.
void space_motion_update(SpaceMotionState* state, const ages_physanim_space_settings& settings, const ages_vec3& up,
                         const ages_transform& sim_to_world, float dt, SpaceMotion* out);

// The moving frame's effect on one body, as accelerations to ADD to it (already
// negated): -(linear + drag + coriolis + centrifugal + euler), and -angular.
// position and velocity are the body's centre of mass in SIM space; the damping
// rates (1/T) are the body's, used for the drag toward the frame's velocity.
void space_body_acceleration(const SpaceMotion& motion, const ages_physanim_space_settings& settings,
                             const ages_vec3& position, const ages_vec3& velocity, float linear_damping, float angular_damping,
                             ages_vec3* out_linear, ages_vec3* out_angular);

// Extra acceleration for a gravity multiplier: gravity * (multiplier - 1).
ages_vec3 gravity_multiplier_acceleration(const ages_vec3& gravity, float multiplier);

// ---- pose write-back (PhysAnim, AnimNode_RigidBody) -------------------------

// Blend simulated bodies into an animated pose.
//   anim_model      [bone_count] animated pose, MODEL space (scale kept).
//   body_of_bone    [bone_count] body index or -1.
//   body_model      [body_count] simulated body transforms, MODEL space.
//   body_weight     [body_count] 0..1.
// For each bone in order: its local = animated local, or lerp(animated local,
// inverse(physical parent) * body_model, weight) for a bone with a body; the
// result is the parent's result composed with that local. The physical parent is
// the nearest ancestor's body (weight > 0) followed by the locals below it. out_model may alias anim_model.
// A bone with weight 0 (or no body) whose ancestors are all unchanged is copied
// from anim_model bit for bit.
// local_scratch holds bone_count transforms.
void blend_pose(const int32_t* parents, uint32_t bone_count, const ages_transform* anim_model, const int32_t* body_of_bone,
                const ages_transform* body_model, const float* body_weight, ages_transform* local_scratch,
                ages_transform* out_model);

} // namespace ages::physanim::epic
