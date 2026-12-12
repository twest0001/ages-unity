// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/ChaosCloth/Source/ChaosCloth/Public/ChaosCloth/ChaosClothConfig.h,
//   Engine/Plugins/ChaosCloth/Source/ChaosCloth/Private/ChaosCloth/ChaosClothConfig.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// AGES changes: UObject properties become one plain struct; the solver properties
// with no UChaosClothConfig field take the evolution's property defaults.

#include "epic/core/config_defaults.hpp"

namespace ages {
namespace cloth {

void config_defaults_ue(ages_cloth_config& c)
{
    c.mass_mode = AGES_CLOTH_MASS_DENSITY;
    c.uniform_mass = 0.00015f;
    c.total_mass = 0.5f;
    c.density = 0.35f;
    c.min_per_particle_mass = 0.0001f;

    c.edge_stiffness = {1.f, 1.f};
    c.bending_stiffness = {1.f, 1.f};
    c.use_bending_elements = 0;
    c.buckling_ratio = 0.f;
    c.buckling_stiffness = {1.f, 1.f};
    c.flatness_ratio = {0.f, 1.f};
    c.area_stiffness = {1.f, 1.f};
    c.volume_stiffness = 0.f;
    c.tether_stiffness = {1.f, 1.f};
    c.tether_scale = {1.f, 1.f};
    c.use_geodesic_distance = 1;
    c.shape_target_stiffness = 0.f;

    c.collision_thickness = 1.0f;
    c.friction_coefficient = 0.8f;
    c.use_ccd = 0;
    c.use_self_collisions = 0;
    c.self_collision_thickness = 2.0f;
    c.self_collision_friction = 0.0f;
    c.use_self_intersections = 0;
    c.use_self_collision_spheres = 0;
    c.self_collision_sphere_radius = 0.5f;
    c.self_collision_sphere_stiffness = 1.f;
    c.self_collision_sphere_radius_cull_multiplier = 1.f;
    c.use_legacy_backstop = 0;

    c.damping_coefficient = 0.01f;
    c.local_damping_coefficient = 0.f;

    c.use_point_based_wind_model = 0;
    c.drag = {0.035f, 1.f};
    c.enable_outer_drag = 0;
    c.outer_drag = {0.035f, 1.f};
    c.lift = {0.035f, 1.f};
    c.enable_outer_lift = 0;
    c.outer_lift = {0.035f, 1.f};
    c.pressure = {0.0f, 1.f};

    c.use_gravity_override = 0;
    c.gravity_scale = 1.f;

    c.anim_drive_stiffness = {0.f, 1.f};
    c.anim_drive_damping = {0.f, 1.f};

    c.velocity_scale_space = AGES_CLOTH_VELOCITY_SPACE_REFERENCE_BONE;
    c.linear_velocity_scale = {0.75f, 0.75f, 0.75f};
    c.enable_linear_velocity_clamping = 0;
    c.max_linear_velocity = {1000.f, 1000.f, 1000.f};
    c.enable_linear_acceleration_clamping = 0;
    c.max_linear_acceleration = {60000.f, 60000.f, 60000.f};
    c.angular_velocity_scale = 0.75f;
    c.enable_angular_velocity_clamping = 0;
    c.max_angular_velocity = 200.f;
    c.enable_angular_acceleration_clamping = 0;
    c.max_angular_acceleration = 12000.f;
    c.fictitious_forces_model = AGES_CLOTH_FICTITIOUS_FULL_SCALE;
    c.fictitious_angular_scale = 1.f;

    c.iteration_count = 1;
    c.max_iteration_count = 10;
    c.subdivision_count = 1;
    c.use_local_space_simulation = 1;
    c.use_xpbd_constraints = 0;

    c.solver_frequency = 60.f;
    c.dynamic_substep_delta_time = 0.f;
    c.enable_num_self_collision_substeps = 0;
    c.num_self_collision_substeps = 1;
}

}  // namespace cloth
}  // namespace ages
