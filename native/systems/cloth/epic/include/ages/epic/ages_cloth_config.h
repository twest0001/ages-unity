// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/ChaosCloth/Source/ChaosCloth/Public/ChaosCloth/ChaosClothConfig.h (UChaosClothConfig,
//   UChaosClothSharedSimConfig), Engine/Plugins/ChaosCloth/Source/ChaosCloth/Private/ChaosCloth/ChaosWeightMapTarget.h,
//   Engine/Source/Runtime/ClothingSystemRuntimeCommon/Public/ClothConfig.h (EClothMassMode),
//   Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/SoftsSimulationSpace.h,
//   Engine/Plugins/ChaosCloth/Source/ChaosCloth/Public/ChaosCloth/ChaosClothingSimulationSolver.h
//   (EChaosClothingSimulationSolverFictitiousForcesModel),
//   Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/SoftsEvolution.cpp (solver property defaults)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ages_cloth_config.h - the cloth settings of the "cloth" system, field for field
// from the 5.9 originals, as plain C. Lead-owned contract
// (docs/systems/cloth/DESIGN.md section 4.3). Passed as `const void*` through
// ages_cloth.h: ages_cloth_asset_cook_desc.config, ages_cloth_instance_desc.config,
// instance_set_config and config_default.
//
// Conversions from the originals (DESIGN section 8): lengths are host units (L),
// linear velocities L/s, accelerations L/s^2, area density kg/m^2 (SI, as 5.9's
// Density), angles radians, booleans uint32_t (0 or 1), enums int32_t. Vector
// settings that 5.9 evaluates in the reference bone's frame (linear velocity
// scale, max linear velocity and acceleration) stay per-axis in that bone's local
// frame; `gravity` is a world vector. config_default fills the 5.9 defaults
// converted with the host's ages_space; the defaults below are quoted in the
// original units. Set size and version before use.
#ifndef AGES_EPIC_CLOTH_CONFIG_H
#define AGES_EPIC_CLOTH_CONFIG_H

#include "ages/ages_cloth.h"

AGES_BEGIN_C

#define AGES_CLOTH_CONFIG_VERSION 1u

/* Weight-map targets (EWeightMapTargetCommon + EChaosWeightMapTarget; the numbering
 * is 5.9's so painted data keeps its meaning). ages_cloth_weight_map_desc.target. */
#define AGES_CLOTH_MAP_MAX_DISTANCE         1   /* L; particles below 0.1 cm are kinematic (5.9 KinematicDistanceThreshold) */
#define AGES_CLOTH_MAP_BACKSTOP_DISTANCE    2   /* L */
#define AGES_CLOTH_MAP_BACKSTOP_RADIUS      3   /* L */
#define AGES_CLOTH_MAP_ANIM_DRIVE_STIFFNESS 4
#define AGES_CLOTH_MAP_ANIM_DRIVE_DAMPING   5
#define AGES_CLOTH_MAP_TETHER_STIFFNESS     6   /* FirstUserTarget */
#define AGES_CLOTH_MAP_TETHER_SCALE         7
#define AGES_CLOTH_MAP_DRAG                 8
#define AGES_CLOTH_MAP_LIFT                 9
#define AGES_CLOTH_MAP_EDGE_STIFFNESS       10
#define AGES_CLOTH_MAP_BENDING_STIFFNESS    11
#define AGES_CLOTH_MAP_AREA_STIFFNESS       12
#define AGES_CLOTH_MAP_BUCKLING_STIFFNESS   13
#define AGES_CLOTH_MAP_PRESSURE             14
#define AGES_CLOTH_MAP_FLATNESS_RATIO       15
#define AGES_CLOTH_MAP_OUTER_DRAG           16
#define AGES_CLOTH_MAP_OUTER_LIFT           17
#define AGES_CLOTH_MAP_TETHER_ENDS_MASK     201 /* after LastUserTarget (200); tether ends = kinematic particles also below the threshold here */

/* mass_mode (EClothMassMode) */
#define AGES_CLOTH_MASS_UNIFORM 0
#define AGES_CLOTH_MASS_TOTAL   1
#define AGES_CLOTH_MASS_DENSITY 2

/* velocity_scale_space (EChaosSoftsSimulationSpace) */
#define AGES_CLOTH_VELOCITY_SPACE_WORLD          0
#define AGES_CLOTH_VELOCITY_SPACE_COMPONENT      1
#define AGES_CLOTH_VELOCITY_SPACE_REFERENCE_BONE 2

/* fictitious_forces_model (EChaosClothingSimulationSolverFictitiousForcesModel) */
#define AGES_CLOTH_FICTITIOUS_NONE          0
#define AGES_CLOTH_FICTITIOUS_LEGACY        1
#define AGES_CLOTH_FICTITIOUS_APPLIED_SCALE 2
#define AGES_CLOTH_FICTITIOUS_FULL_SCALE    3

typedef struct ages_cloth_config {
    uint32_t size; uint32_t version;              /* sizeof, AGES_CLOTH_CONFIG_VERSION */

    /* ---- UChaosClothConfig: mass ---- */
    int32_t  mass_mode;                           /* DENSITY */
    float    uniform_mass;                        /* 0.00015 kg per particle */
    float    total_mass;                          /* 0.5 kg */
    float    density;                             /* 0.35 kg/m^2 */
    float    min_per_particle_mass;               /* 0.0001 kg */

    /* ---- stiffness (weighted by the matching AGES_CLOTH_MAP_*) ---- */
    ages_cloth_weighted edge_stiffness;           /* {1, 1} */
    ages_cloth_weighted bending_stiffness;        /* {1, 1} */
    uint32_t use_bending_elements;                /* false */
    float    buckling_ratio;                      /* 0 */
    ages_cloth_weighted buckling_stiffness;       /* {1, 1} */
    ages_cloth_weighted flatness_ratio;           /* {0, 1} */
    ages_cloth_weighted area_stiffness;           /* {1, 1} */
    float    volume_stiffness;                    /* 0 */
    ages_cloth_weighted tether_stiffness;         /* {1, 1} */
    ages_cloth_weighted tether_scale;             /* {1, 1} */
    uint32_t use_geodesic_distance;               /* true */
    float    shape_target_stiffness;              /* 0 */

    /* ---- collision ---- */
    float    collision_thickness;                 /* 1 cm */
    float    friction_coefficient;                /* 0.8 */
    uint32_t use_ccd;                             /* false */
    uint32_t use_self_collisions;                 /* false */
    float    self_collision_thickness;            /* 2 cm */
    float    self_collision_friction;             /* 0 */
    uint32_t use_self_intersections;              /* false */
    uint32_t use_self_collision_spheres;          /* false */
    float    self_collision_sphere_radius;        /* 0.5 cm */
    float    self_collision_sphere_stiffness;     /* 1 */
    float    self_collision_sphere_radius_cull_multiplier; /* 1 */
    uint32_t use_legacy_backstop;                 /* false */

    /* ---- damping ---- */
    float    damping_coefficient;                 /* 0.01 */
    float    local_damping_coefficient;           /* 0 */

    /* ---- aerodynamics ---- */
    uint32_t use_point_based_wind_model;          /* false */
    ages_cloth_weighted drag;                     /* {0.035, 1} */
    uint32_t enable_outer_drag;                   /* false */
    ages_cloth_weighted outer_drag;               /* {0.035, 1} */
    ages_cloth_weighted lift;                     /* {0.035, 1} */
    uint32_t enable_outer_lift;                   /* false */
    ages_cloth_weighted outer_lift;               /* {0.035, 1} */
    ages_cloth_weighted pressure;                 /* {0, 1} */

    /* ---- gravity ---- */
    uint32_t use_gravity_override;                /* false: the step item's world gravity is used */
    float    gravity_scale;                       /* 1 (scales the world gravity, not the override) */
    ages_vec3 gravity;                            /* (0, 0, -980.665) cm/s^2 = -space.up * 9.80665 m/s^2 */

    /* ---- animation drive ---- */
    ages_cloth_weighted anim_drive_stiffness;     /* {0, 1} */
    ages_cloth_weighted anim_drive_damping;       /* {0, 1} */

    /* ---- reference-space velocities and fictitious forces ---- */
    int32_t  velocity_scale_space;                /* REFERENCE_BONE */
    ages_vec3 linear_velocity_scale;              /* (0.75, 0.75, 0.75) */
    uint32_t enable_linear_velocity_clamping;     /* false */
    ages_vec3 max_linear_velocity;                /* (1000, 1000, 1000) cm/s */
    uint32_t enable_linear_acceleration_clamping; /* false */
    ages_vec3 max_linear_acceleration;            /* (60000, 60000, 60000) cm/s^2 */
    float    angular_velocity_scale;              /* 0.75 */
    uint32_t enable_angular_velocity_clamping;    /* false */
    float    max_angular_velocity;                /* 200 (5.9 unit kept; Track A confirms rad/s against SoftsExternalForces) */
    uint32_t enable_angular_acceleration_clamping; /* false */
    float    max_angular_acceleration;            /* 12000 (same) */
    int32_t  fictitious_forces_model;             /* FULL_SCALE */
    float    fictitious_angular_scale;            /* 1 */

    /* ---- UChaosClothSharedSimConfig ---- */
    int32_t  iteration_count;                     /* 1 (at 60 Hz; time-dependent) */
    int32_t  max_iteration_count;                 /* 10 */
    int32_t  subdivision_count;                   /* 1 (substeps) */
    uint32_t use_local_space_simulation;          /* true */
    uint32_t use_xpbd_constraints;                /* false (5.9: experimental) */

    /* ---- solver properties with no UChaosClothConfig field (5.9 property defaults) ---- */
    float    solver_frequency;                    /* 60 Hz (EvolutionSolverDefault) */
    float    dynamic_substep_delta_time;          /* 0 = off; seconds here (5.9 stores milliseconds) */
    uint32_t enable_num_self_collision_substeps;  /* false */
    int32_t  num_self_collision_substeps;         /* 1 */
} ages_cloth_config;
AGES_ASSERT_SIZE(ages_cloth_config, 360);

AGES_END_C

#endif /* AGES_EPIC_CLOTH_CONFIG_H */
