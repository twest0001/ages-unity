// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/SoftsEvolution.h, Private/Chaos/SoftsEvolution.cpp;
//   Engine/Plugins/ChaosCloth/Source/ChaosCloth/Public/ChaosCloth/ChaosClothingSimulationSolver.h,
//   Private/ChaosCloth/ChaosClothingSimulationSolver.cpp, ChaosClothConstraints.cpp,
//   ChaosClothingSimulationCloth.cpp, ChaosClothingSimulationContextCommon.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// cloth internal contract (lead-owned). How one instance steps (Track A) and how
// every track runs data-parallel loops without owning threads or changing results.
//
// 5.9 keeps all cloths in one FClothingSimulationSolver with one FEvolution; the
// evolution runs PhysicsParallelFor over soft-body groups and each group runs its
// rule lists. Here an Instance is one soft-body group with its own particles,
// constraints and colliders, and the solver-level per-frame work (old/new swap,
// substep count, pre-simulation transforms, teleport, post-step normals) moves into
// instance_step. The rule order is fixed below and is part of the contract: Track B
// plugs collision and self-collision into the marked phases.
#ifndef AGES_CLOTH_SOLVER_HPP
#define AGES_CLOTH_SOLVER_HPP

#include "ages/cloth/colliders.hpp"
#include "ages/cloth/mesh.hpp"

struct ages_host_api;

namespace ages {
namespace cloth {

// ---- deterministic data-parallel loops -----------------------------------------
// The only way library code runs a loop in parallel. Splits [0, count) into fixed
// chunks of `grain` items (the split depends on count and grain only, never on the
// worker count), and runs them through ages_host_api::parallel_for when `host` is
// set and allowed this call, else serially in chunk order. A body must write only
// to its own chunk's items or to per-chunk scratch (chunk index, not worker index,
// when the scratch is merged), so results are bit-identical either way.
struct Parallel {
    const ages_host_api* host;   // null = always serial (RANGE calls, SERIAL instances, offline tests)
    uint32_t allowed;            // AGES_CAP_HOST_PARALLEL granted and AGES_HOST_FLAG_FRAME_PARALLEL set
    uint32_t min_count;          // below this, serial (fan-out overhead)
};

typedef void (*ChunkFn)(void* user, uint32_t chunk_index, uint32_t begin, uint32_t end, uint32_t worker_index);
void parallel_chunks(const Parallel& par, uint32_t count, uint32_t grain, ChunkFn fn, void* user);
inline uint32_t chunk_count(uint32_t count, uint32_t grain) { return grain ? (count + grain - 1) / grain : 0; }

// ---- rule order (5.9 FEvolution::AdvanceOneTimeStep for one group) --------------
// Per step (instance_step, before substeps):
//   swap old/new animation positions, normals and collider transforms; skin the sim
//   mesh (mesh.hpp skin_sim_mesh) into the new animation arrays; update collider
//   transforms from bones; apply the reference-space/local-space transform and the
//   velocity-scale / fictitious-force model (ApplyPreSimulationTransforms); teleport.
// Per substep s (alpha = (s + 1) / num_substeps):
//   1  CollisionKinematicUpdate      lerp/slerp colliders old->new by alpha, derive v, w
//   2  PreSubstepParallelInit        interpolate animation positions/normals by alpha
//   3  KinematicUpdate               P = interpolated animation position where inv_m == 0
//   4  ExternalForces + EulerStep    gravity, wind/aerodynamics, fictitious forces,
//                                    velocity damping, local damping, then P = X + V*dt
//   5  PostInitialGuessParallelInit  [B] self_collision_init when ctx.detect_self_collisions
//   6  PreSubstepConstraints         long-range tethers, [B] self_intersection_pre_substep
//   7  for each PBD iteration:
//        PerIterationPBD             stretch, bending, area, extreme deformation (check),
//                                    max distance, backstop, anim drive, shape target
//        PerIterationCollision       [B] body_collision_apply (planar when iterations > 1)
//        PerIterationPostCollision   [B] self_collision_apply
//   8  PostStep                      V = (P - X) / dt, X = P (friction velocity fix-ups)
//   9  PostSubstepConstraints        [B] self_intersection_post_substep
// Per step, after substeps: extreme deformation reset, post-step normals
// (mesh.hpp normals from the triangle mesh), LOD transition, write state flags.
// Within one PBD rule, constraints run in their cooked colour order (graph coloring
// by mesh only); colours run serially, items inside a colour may run through
// parallel_chunks.
enum class Phase : uint8_t {
    CollisionKinematicUpdate = 1,
    PreSubstepParallelInit = 2,
    KinematicUpdate = 3,
    ExternalForcesAndEuler = 4,
    PostInitialGuessParallelInit = 5,
    PreSubstepConstraints = 6,
    PerIterationPBD = 7,
    PerIterationCollision = 8,
    PerIterationPostCollision = 9,
    PostStep = 10,
    PostSubstepConstraints = 11,
};

// ---- one step of one instance -----------------------------------------------------
// Everything instance_step reads besides the instance itself, already converted to
// internal units and solver axes (src/units.hpp) by the ABI glue. Mirrors
// FClothingSimulationContextCommon plus the solver's frame values.
struct StepInput {
    Real delta_time;                    // clamped by the glue to the instance's max_physics_delta
    Real velocity_scale;                // 5.9 VelocityScale (dt ratio when the frame is clamped)
    RigidTransform3 component_to_world;
    const RigidTransform3* bone_transforms;   // component space, instance bone order
    int32_t bone_count;
    uint32_t teleport;                  // 0 none, 1 teleport, 2 teleport and reset (5.9 EClothingTeleportMode)
    Vec3 world_gravity;
    Vec3 wind_velocity;                 // internal cm/s
    Real wind_density;                  // 5.9 FluidDensity in the internal unit (kg/cm^3)
    const RigidTransform3* world_collider_transforms;  // this step's world colliders, solver space
    const Shape* world_collider_shapes;
    int32_t world_collider_count;
    uint32_t write_debug;               // AGES_CLOTH_DEBUG_* bits the glue wants recorded
};

struct StepOutput {
    int32_t substeps;
    int32_t iterations;
    uint32_t state_flags;               // AGES_CLOTH_STATE_*
    uint32_t _pad0;
    AABB3 bounds;                       // solver space
};

struct Instance;                        // Track A: particles, constraints, BodyCollision, SelfCollision, state

void instance_step(Instance& inst, const StepInput& in, const Parallel& par, StepOutput& out);

}  // namespace cloth
}  // namespace ages

#endif  // AGES_CLOTH_SOLVER_HPP
