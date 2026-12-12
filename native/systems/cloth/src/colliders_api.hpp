// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// colliders_api.hpp - Track B's hooks for the plugin glue and the evolution
// (docs/systems/cloth/tracks/B-collision.md). One InstanceCollision per cloth
// instance holds its collider set (shapes and collision particles), its
// BodyCollision and its SelfCollision.
//
// Call classes: functions marked MAIN allocate through the host; every other
// function never allocates and never calls the host, so it is safe inside
// step_range. Calls on one InstanceCollision are never concurrent.
//
// Frame order (A calls):
//   per step     collision_convert_world         this step's world colliders
//                collision_begin_step            old <- previous, new <- this step
//                collision_pre_simulation_transform   when the local space moved
//                collision_reset_start_pose      first step, reset, teleport-reset
//   per substep  collision_kinematic_update      phase 1 (X, R, V, W)
//                self_collision_init             phase 5 (colliders.hpp)
//                self_intersection_pre_substep   phase 6
//                body_collision_apply            phase 8, every iteration
//                self_collision_apply            phase 9
//                self_intersection_post_substep  phase 11
#ifndef AGES_CLOTH_COLLIDERS_API_HPP
#define AGES_CLOTH_COLLIDERS_API_HPP

#include "ages/ages_plugin.h"
#include "ages/cloth/colliders.hpp"
#include "ages/cloth/solver.hpp"
#include "ages/epic/ages_cloth_config.h"

#include "asset_view.hpp"
#include "units.hpp"

namespace ages {
namespace cloth {

struct InstanceCollision;

// ---- ABI helpers --------------------------------------------------------------

// Argument validation of one public collider (type, flags, finite floats, unit
// quaternion within 1e-3, non-negative radii and extents, convex counts and
// pointers, bone < bone_count or AGES_CLOTH_INDEX_NONE). World colliders ignore
// `bone`. Returns AGES_OK or AGES_ERR_INVALID_ARG.
ages_result validate_collider(const ages_cloth_collider& collider, uint32_t bone_count, bool world);

// ---- MAIN ----------------------------------------------------------------------

struct CollisionCreateDesc {
    const ages_host_api* host;
    Units units;
    const ages_cloth_collider* colliders;   // bone-attached, validated, host units; copied
    uint32_t collider_count;
    uint32_t world_collision;               // non-zero: reserve room for AGES_CLOTH_MAX_WORLD_COLLIDERS
    const ages_cloth_config* config;        // host units
    const LodView* lod;                     // triangles and self-collision subset; the blob outlives the object
    const Real* inv_m;                      // lod->particle_count entries, copied
};
ages_result collision_create(const CollisionCreateDesc& desc, InstanceCollision** out);
void collision_destroy(InstanceCollision* c);                                       // null is allowed
ages_result collision_set_colliders(InstanceCollision& c, const ages_cloth_collider* colliders, uint32_t count);
ages_result collision_set_config(InstanceCollision& c, const ages_cloth_config& config);
ages_result collision_set_lod(InstanceCollision& c, const LodView& lod, const Real* inv_m);

// ---- per step -------------------------------------------------------------------

// This step's world colliders (host units, host world space), converted into the
// object. world_to_solver is in internal cm; its scale (uniform) scales the shapes.
// shapes/transforms go into StepInput::world_collider_shapes / _transforms; planes
// and points referenced by the shapes live in collision_pools(). Disabled entries
// are skipped. `clamped` is set when some colliders did not fit.
struct WorldColliders {
    const Shape* shapes;
    const RigidTransform3* transforms;      // solver space
    int32_t count;
    uint32_t clamped;                       // report AGES_CLOTH_STATE_WORLD_COLLIDERS_CLAMPED
};
WorldColliders collision_convert_world(InstanceCollision& c, const ages_cloth_collider* colliders, uint32_t count,
                                       const RigidTransform3& world_to_solver);

// Swaps old/new: instance colliders get base * bones[bone] * component_to_solver,
// world colliders take `world` (as returned above; null/0 when unused).
// `bones` are component-space transforms in instance bone order (internal cm).
void collision_begin_step(InstanceCollision& c, const RigidTransform3* bones, int32_t bone_count,
                          const RigidTransform3& component_to_solver, const WorldColliders* world);
// 5.9 ApplyPreSimulationTransforms for collision particles: old = old * transform,
// old.translation -= delta_local_space_location, X/R = old.
void collision_pre_simulation_transform(InstanceCollision& c, const RigidTransform3& group_space_transform,
                                        const Vec3& delta_local_space_location);
// old = new, X/R = new, no velocity (5.9 ResetCollisionStartPose).
void collision_reset_start_pose(InstanceCollision& c);
// Per substep, phase 1: X = lerp, R = slerp by alpha, V and W from the delta; saves
// the previous X/R for CCD and clears the collided flags.
void collision_kinematic_update(InstanceCollision& c, Real alpha, Real dt);

// For self_collision_init / apply fan-out on large cloths (default: serial).
void collision_set_parallel(InstanceCollision& c, const Parallel& par);

// ---- accessors --------------------------------------------------------------------

CollisionParticlesRange collision_particles(InstanceCollision& c);   // instance colliders first, then world
ShapePools collision_pools(const InstanceCollision& c);              // pools.shapes[i] is particle i
BodyCollision* collision_body(InstanceCollision& c);                 // never null
SelfCollision* collision_self(InstanceCollision& c);                 // null when self-collision is off
// Pass to body_collision_apply when AGES_CLOTH_FRAME_RECORD_DEBUG is set (else
// null). Cleared by collision_kinematic_update, so it holds the last substep.
DebugContacts* collision_debug_contacts(InstanceCollision& c);
void collision_set_record_debug(InstanceCollision& c, uint32_t record);  // self-collision pairs

// ---- debug lines (READ) --------------------------------------------------------------

struct DebugLineSink {
    void (*line)(void* user, const Vec3& a, const Vec3& b, uint32_t what);   // solver space, internal cm
    void* user;
};
// `what`: AGES_CLOTH_DEBUG_COLLIDERS | _CONTACTS | _SELF_COLLISION bits; others ignored.
void collision_debug_lines(const InstanceCollision& c, uint32_t what, const DebugLineSink& sink);

// ---- state (inside A's CSIM chunk) ------------------------------------------------------

// Collider kinematics that persist between steps (old transforms of instance and
// world colliders). write() writes exactly state_size() bytes. read() expects an
// object created from the same colliders and never allocates.
uint64_t collision_state_size(const InstanceCollision& c);
void collision_state_write(const InstanceCollision& c, void* out);
ages_result collision_state_read(InstanceCollision& c, const void* data, uint64_t size);

// ---- internal units (src/colliders_api.cpp -> epic/collision) -------------------------
// The glue converts host units; the code under epic/ never does. Not for A.

struct ColliderDesc {                   // one collider in internal cm, its own frame
    int32_t type;                       // AGES_CLOTH_COLLIDER_*
    int32_t bone;                       // instance bone, or kIndexNone
    uint32_t flags;
    Vec3 p0;
    Vec3 p1;
    Real radius0;
    Real radius1;
    Rotation3 rotation;
    Vec3 half_extents;
    Vec3 one_sided_normal;
    int32_t plane_count;                // filled into the slots collider_slots() returned
    int32_t point_count;
};

struct SelfCollisionSettings {
    uint32_t use_self_collisions;
    uint32_t use_self_intersections;
    uint32_t use_self_collision_spheres;
    Real thickness;
    Real friction_coefficient;
    Real sphere_radius;
    Real sphere_stiffness;
    Real sphere_radius_cull_multiplier;
};

// MAIN: an empty object with its body (and, when enabled, self) collision.
ages_result collision_create_internal(const ages_host_api* host, const LodView& lod, const Real* inv_m, const Vec3& up,
                                      const CollisionSettings& body, const SelfCollisionSettings& self_settings,
                                      InstanceCollision** out);
ages_result collision_apply_settings(InstanceCollision& c, const CollisionSettings& body,
                                     const SelfCollisionSettings& self_settings);
Units& collision_units(InstanceCollision& c);

// MAIN: drop the bone-attached colliders and size the pools.
ages_result collision_reserve(InstanceCollision& c, uint32_t collider_count, uint32_t plane_count, uint32_t point_count,
                              uint32_t world_collision);
// Plane (4 Reals each) and point storage for the next collider; false when full.
bool collision_slots(InstanceCollision& c, bool world, int32_t plane_count, int32_t point_count, Real** planes,
                     Vec3** points);
// Appends the collider described; false when it does not fit.
bool collision_add_instance(InstanceCollision& c, const ColliderDesc& desc);
void collision_world_begin(InstanceCollision& c);
bool collision_add_world(InstanceCollision& c, const ColliderDesc& desc, const RigidTransform3& world_to_solver);
WorldColliders collision_world_end(InstanceCollision& c, bool clamped);

}  // namespace cloth
}  // namespace ages

#endif  // AGES_CLOTH_COLLIDERS_API_HPP
