// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/PBDJointConstraintTypes.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
//
// ages_phys internal contract (lead-owned): FPBDJointSettings and FPBDJointSolverSettings
// field for field (internal units), shared by Track B (world, state blob, ABI
// conversion in src/) and Track C (joint solver). UserData is dropped (the ABI keeps
// `user` beside it). Booleans stay bool here: this struct never crosses the ABI.
#ifndef AGES_PHYS_JOINT_SETTINGS_HPP
#define AGES_PHYS_JOINT_SETTINGS_HPP

#include "ages/phys/math.hpp"

namespace ages {
namespace phys {

enum class JointMotionType : int32_t { Free, Limited, Locked };
enum class JointForceMode : int32_t { Acceleration, Force };
enum class PlasticityType : int32_t { Free, Shrink, Grow };
// Order of angular settings in vectors: twist, swing1, swing2 (EJointAngularConstraintIndex).
enum class JointAngularConstraintIndex : int32_t { Twist, Swing2, Swing1 };

struct JointConstants {
    // Constraint-space axes: twist X, swing1 Z, swing2 Y (FJointConstants). Frame-local, never world axes.
    static Vec3 twist_axis() { return Vec3(1, 0, 0); }
    static Vec3 swing1_axis() { return Vec3(0, 0, 1); }
    static Vec3 swing2_axis() { return Vec3(0, 1, 0); }
};

struct JointSettings {
    RigidTransform3 connector_transforms[2];   // [child, parent]
    Real stiffness = 1;
    Real linear_projection = 0;
    Real angular_projection = 0;
    Real shock_propagation = 0;
    Real teleport_distance = 0;
    Real teleport_angle = 0;
    Real parent_inv_mass_scale = 1;
    bool collision_enabled = true;
    bool projection_enabled = false;
    bool shock_propagation_enabled = false;
    bool mass_conditioning_enabled = true;
    bool use_linear_solver = true;
    JointMotionType linear_motion_types[3] = {JointMotionType::Locked, JointMotionType::Locked, JointMotionType::Locked};
    Real linear_limit = 0;
    JointMotionType angular_motion_types[3] = {JointMotionType::Free, JointMotionType::Free, JointMotionType::Free};
    Vec3 angular_limits;                         // radians; twist, swing1, swing2
    bool soft_linear_limits_enabled = false;
    bool soft_twist_limits_enabled = false;
    bool soft_swing_limits_enabled = false;
    JointForceMode linear_soft_force_mode = JointForceMode::Acceleration;
    JointForceMode angular_soft_force_mode = JointForceMode::Acceleration;
    Real soft_linear_stiffness = 0;
    Real soft_linear_damping = 0;
    Real soft_twist_stiffness = 0;
    Real soft_twist_damping = 0;
    Real soft_swing_stiffness = 0;
    Real soft_swing_damping = 0;
    Real linear_restitution = 0;
    Real twist_restitution = 0;
    Real swing_restitution = 0;
    Real linear_contact_distance = 0;
    Real twist_contact_distance = 0;
    Real swing_contact_distance = 0;
    Vec3 linear_drive_position_target;
    Vec3 linear_drive_velocity_target;
    bool linear_position_drive_enabled[3] = {false, false, false};
    bool linear_velocity_drive_enabled[3] = {false, false, false};
    JointForceMode linear_drive_force_mode = JointForceMode::Acceleration;
    Vec3 linear_drive_stiffness;
    Vec3 linear_drive_damping;
    Vec3 linear_drive_max_force;
    Rotation3 angular_drive_position_target;
    Vec3 angular_drive_velocity_target;
    bool angular_slerp_position_drive_enabled = false;
    bool angular_slerp_velocity_drive_enabled = false;
    bool angular_twist_position_drive_enabled = false;
    bool angular_twist_velocity_drive_enabled = false;
    bool angular_swing_position_drive_enabled = false;
    bool angular_swing_velocity_drive_enabled = false;
    JointForceMode angular_drive_force_mode = JointForceMode::Acceleration;
    Vec3 angular_drive_stiffness;
    Vec3 angular_drive_damping;
    Vec3 angular_drive_max_torque;
    Real linear_break_force = 0;                 // internal: 0 here means "max" after sanitize
    Real linear_violation_callback_threshold = 0;
    Real linear_plasticity_limit = 0;
    PlasticityType linear_plasticity_type = PlasticityType::Free;
    Real linear_plasticity_initial_distance_squared = 0;
    Real angular_break_torque = 0;
    Real angular_violation_callback_threshold = 0;
    Real angular_plasticity_limit = 0;
    Real contact_transfer_scale = 0;

    void sanitize();   // FPBDJointSettings::Sanitize (Track C)
};

struct JointSolverSettings {   // FPBDJointSolverSettings defaults are set by Track C from the 5.9 constructor
    Real swing_twist_angle_tolerance;
    Real position_tolerance;
    Real angle_tolerance;
    Real min_parent_mass_ratio;
    Real max_inertia_ratio;
    Real min_solver_stiffness;
    Real max_solver_stiffness;
    int32_t num_iterations_at_max_solver_stiffness;
    int32_t num_shock_propagation_iterations;
    bool use_simd;
    bool sort_enabled;
    bool solve_position_last;
    bool use_position_based_drives;
    bool enable_twist_limits;
    bool enable_swing_limits;
    bool enable_drives;
    bool _pad0;
};

}  // namespace phys
}  // namespace ages

#endif  // AGES_PHYS_JOINT_SETTINGS_HPP
