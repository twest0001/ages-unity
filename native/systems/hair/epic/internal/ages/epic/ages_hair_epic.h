// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/HairStrands/Shaders/Private/Niagara{HookeSpringMaterial,AngularSpringMaterial,
//           CosseratRodMaterial,StaticCollisionConstraint,StrandsExternalForce,DataInterfaceHairStrandsTemplate}.ush,
//           Source/HairStrandsCore/Private/{GroomBuilder,GroomBindingBuilder,GroomAssetPhysics}.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Internal C declarations of the ported algorithms. Lead-owned contract between
// Track A (sim_*, defaults) and Track B (cook_*). Not part of the public ABI.
//
// Kernel units are centimetres, grams, seconds (as in the originals); the caller
// converts. A guide's solver arrays hold count = points_per_guide + 1 nodes:
// node 0 is a virtual node one edge length behind the root (opposite the first
// edge, as the original builds it), node 1 is the root, the rest follow. Nodes 0
// and 1 are kinematic (inv_mass 0) and no function moves them.

#ifndef AGES_HAIR_EPIC_H
#define AGES_HAIR_EPIC_H

#include "ages/ages_hair.h"

AGES_BEGIN_C

#define AGES_HAIR_EPIC_GPA_TO_CGS 1.0e10f /* 1 GPa in g/(cm s^2) */

// One guide's working arrays, each [count].
typedef struct ages_hair_epic_guide {
    ages_vec3*       position;
    const ages_vec3* previous;    // position at the start of the step
    ages_quat*       orientation; // material frames (springs) or rod orientations
    const float*     inv_mass;
    uint32_t         count;
    uint32_t         _pad0;
} ages_hair_epic_guide;

// ---- defaults (Track A: epic/hair_defaults.c) ------------------------------
// Fills every field of the UE groom physics defaults, converted to the units of
// ages_hair_params. Gravity is -up * 9.81.
void ages_hair_epic_default_params(const ages_space* space, ages_hair_params* out);

// ---- mass and compliance (Track A: epic/hair_sim_mass.c) -------------------
float ages_hair_epic_node_mass(float density_g_cm3, float thickness_cm, float strand_length_cm,
                               uint32_t point_count, uint32_t point);
// XPBD compliance and weight of a distance constraint:
// compliance = 4 / (E * pi * t * L * t * dt^2).
void ages_hair_epic_spring_setup(float young_cgs, float thickness_cm, float rest_length_cm, float dt,
                                 float damping, float inv_mass_sum, float* out_compliance, float* out_weight);

// ---- distance springs (Track A: epic/hair_sim_springs.c) -------------------
// span 1 = stretch, 2 = bend, 3 = twist: constraint (i - span, i), solved in the
// original's two-colour order. multipliers[count] persist across iterations.
void ages_hair_epic_spring_solve(const ages_hair_epic_guide* guide, uint32_t span, const float* rest_length_cm,
                                 float dt, float damping, const float* compliance, const float* weight,
                                 float* multipliers);
void ages_hair_epic_spring_project(const ages_hair_epic_guide* guide, uint32_t span, const float* rest_length_cm,
                                   float young_cgs, float thickness_cm, float dt);

// ---- angular springs (Track A: epic/hair_sim_angular.c) --------------------
// Bishop frames: compute from the root orientation (orientation[0]), update each step.
void ages_hair_epic_material_frames_compute(const ages_hair_epic_guide* guide);
void ages_hair_epic_material_frames_update(const ages_hair_epic_guide* guide);
// rest_direction[i] = rest edge (i-1, i) expressed in the frame of point i-2.
void ages_hair_epic_angular_solve(const ages_hair_epic_guide* guide, const ages_vec3* rest_direction,
                                  const float* rest_length_cm, float dt, float damping,
                                  const float* compliance, const float* weight, ages_vec3* multipliers);
void ages_hair_epic_angular_project(const ages_hair_epic_guide* guide, const ages_vec3* rest_direction,
                                    const float* rest_length_cm, float young_cgs, float thickness_cm, float dt);

// ---- Cosserat rods (M3: epic/hair_sim_rods.cpp, not called yet) ------------
// orientation[i - 1] is the frame of edge (i - 1, i). project = 1 runs the final
// pass: nodes in order, positions of the child only.
ages_vec3 ages_hair_epic_node_inertia(float density_g_cm3, float thickness_cm, float strand_length_cm,
                                      uint32_t point_count);
// Stretch rods use ages_hair_epic_spring_setup for compliance and weight.
void ages_hair_epic_align_setup(float young_cgs, float thickness_cm, float rest_length_cm, float dt, float damping,
                                float inv_inertia, float* out_compliance, float* out_weight);
void ages_hair_epic_bend_rod_setup(float young_cgs, float rest_length_cm, float dt, float damping,
                                   float inv_inertia, float inv_inertia_sum, float* out_compliance, float* out_weight);
void ages_hair_epic_stretch_rod_solve(const ages_hair_epic_guide* guide, const float* rest_length_cm, float dt,
                                      float damping, const float* compliance, const float* weight,
                                      ages_vec3* multipliers, int32_t project);
void ages_hair_epic_align_rod_solve(const ages_hair_epic_guide* guide, const ages_quat* previous_orientation,
                                    const float* inv_inertia, const float* rest_length_cm, float dt, float damping,
                                    const float* compliance, const float* weight, ages_vec3* multipliers,
                                    int32_t project);
void ages_hair_epic_bend_rod_solve(const ages_hair_epic_guide* guide, const ages_quat* previous_orientation,
                                   const float* inv_inertia, const float* rest_length_cm,
                                   const ages_quat* rest_darboux, float dt, float damping, const float* compliance,
                                   const float* weight, ages_vec3* multipliers, int32_t project);

// ---- contact response (Track A: epic/hair_sim_contact.c) -------------------
// delta_position = point - contact point, delta_velocity = (point velocity -
// surface velocity) * dt, penetration = required separation along normal.
// Applies the correction with static and kinetic friction; returns 1 on contact.
int32_t ages_hair_epic_contact_response(ages_vec3 delta_position, ages_vec3 delta_velocity, ages_vec3 normal,
                                        float penetration, float static_friction, float kinetic_friction,
                                        int32_t is_projection, ages_vec3* position);

// ---- external forces and integration (Track A: epic/hair_sim_forces.c) -----
void ages_hair_epic_air_drag(float air_drag, ages_vec3 air_velocity, float thickness_cm, ages_vec3 tangent_edge,
                             ages_vec3 velocity, ages_vec3* out_force, ages_vec3* out_gradient);

typedef struct ages_hair_epic_local_motion {
    ages_vec3 linear_acceleration;  // instance space, cm/s^2, already scaled
    ages_vec3 angular_velocity;     // rad/s
    ages_vec3 angular_acceleration; // rad/s^2
} ages_hair_epic_local_motion;

// Implicit-drag step; motion may be null (world-stationary or LOCAL_SPACE off).
void ages_hair_epic_advect(float mass, ages_vec3 force, ages_vec3 force_gradient, float dt,
                           const ages_hair_epic_local_motion* motion, ages_vec3* velocity, ages_vec3* position);

// ---- cooking (Track B: epic/hair_cook_*.c) ---------------------------------
// Recursive-filter smoothing of one curve in place, root fixed (guides only).
void ages_hair_epic_smooth_curve(ages_vec3* points, uint32_t count, float filter);
// Area-metric point removal: writes the indices of `out_count` kept points
// (2 <= out_count <= count) in ascending order. scratch: [count] floats and [count] uint32.
void ages_hair_epic_decimate_curve(const ages_vec3* points, uint32_t count, uint32_t out_count,
                                   uint32_t* out_indices, float* scratch_area, uint32_t* scratch_links);
// Curve decimation: one curve picked at random from each of out_count equal
// buckets of [0, in_count) (1 <= out_count <= in_count). Indices ascend. The
// original uses it for decimation and to generate guides from strands.
void ages_hair_epic_pick_curves(uint32_t in_count, uint32_t out_count, uint32_t seed, uint32_t* out_indices);
// Deterministic curve order so that any prefix covers the groom.
void ages_hair_epic_shuffle_curves(uint32_t curve_count, uint32_t seed, uint32_t* out_order);
// Two nearest guides of a strand by root distance, then the original's final
// selection (randomise, unique) and weights. roots: guide root positions.
void ages_hair_epic_select_guides(ages_vec3 strand_root, const ages_vec3* guide_roots, uint32_t guide_count,
                                  uint32_t flags /* AGES_HAIR_COOK_* */, uint32_t random,
                                  ages_hair_interp* out);

AGES_END_C

#endif // AGES_HAIR_EPIC_H
