// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/PBDSoftsSolverParticles.h, SoftsSolverParticlesRange.h,
//   SoftsSolverCollisionParticles.h, SoftsSolverCollisionParticlesRange.h, ParticlesRange.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// cloth internal contract (lead-owned). The solver's structure-of-arrays views.
// In 5.9 the evolution keeps one global particle array and hands each soft body
// a range of it (FSolverParticlesRange) plus "extra" arrays added with
// AddParticleArray. Here every cloth instance owns its own arrays on host memory,
// so a range is simply the instance's arrays: this is what makes instances
// independent RANGE items (DESIGN section 6). Field names follow 5.9:
//   x        start-of-substep position (X)
//   p_inv_m  predicted position and inverse mass (FPAndInvM; P is the iterate)
//   v        velocity (V); v_prev: velocity before the step (GetVPrev / Acceleration)
//   m, inv_m mass and inverse mass; inv_m == 0 is a kinematic particle
// Track A owns the storage and the evolution; Tracks B and C read and write
// these views only from inside the rules the evolution calls.
#ifndef AGES_CLOTH_PARTICLES_HPP
#define AGES_CLOTH_PARTICLES_HPP

#include "ages/cloth/math.hpp"

namespace ages {
namespace cloth {

template <class T>
struct View {          // TArrayView: non-owning, never reallocated during a step
    T* data;
    int32_t count;
    T& operator[](int32_t i) const { return data[i]; }
};

// One cloth instance's simulation particles (Softs::FSolverParticlesRange).
struct ParticlesRange {
    int32_t size;                 // GetRangeSize()
    int32_t _pad0;
    Vec3* x;
    PAndInvM* p_inv_m;
    Vec3* v;
    Vec3* v_prev;
    Real* m;
    Real* inv_m;
    // Arrays the 5.9 clothing solver adds per particle (AddParticleArray):
    Vec3* normals;                       // Normals (current, post-step)
    Vec3* old_animation_positions;       // OldAnimationPositions
    Vec3* animation_positions;           // AnimationPositions
    Vec3* interpolated_animation_positions; // InterpolatedAnimationPositions (per substep)
    Vec3* old_animation_normals;
    Vec3* animation_normals;
    Vec3* interpolated_animation_normals;
    Vec3* animation_velocities;          // AnimationVelocities
};

// Collider kinematic state of one instance (Softs::FSolverCollisionParticlesRange
// plus the clothing solver's AddCollisionParticleArray arrays). One entry per
// collider: instance colliders first, then this step's world colliders.
struct CollisionParticlesRange {
    int32_t size;
    int32_t instance_collider_count;     // entries [0, instance_collider_count) are bone-attached
    Vec3* x;                             // collider frame origin, solver space
    Rotation3* r;
    Vec3* v;                             // derived by the kinematic update (5.9 SetCollisionKinematicUpdateFunction)
    Vec3* w;
    int32_t* bone_indices;               // CollisionBoneIndices (instance bone, or kIndexNone)
    RigidTransform3* base_transforms;    // CollisionBaseTransforms (collider frame in its bone)
    RigidTransform3* old_transforms;     // OldCollisionTransforms (previous step end, solver space)
    RigidTransform3* transforms;         // CollisionTransforms (this step end, solver space)
    RigidTransform3* last_subframe_transforms_ccd; // LastSubframeCollisionTransformsCCD
    uint8_t* collided;                   // Collided flags (5.9 bool), reset per substep
};

// Per-step context of one instance, filled by the evolution (Track A) and passed to
// every rule. Mirrors FEvolutionGroupContext plus the solver values rules read.
struct StepContext {
    Real dt;                             // substep delta time
    Real time;                           // local time at the end of this substep
    int32_t num_pbd_iterations;          // time-dependent (5.9 AdvanceOneTimeStep)
    int32_t current_pbd_iteration;
    int32_t substep_index;
    int32_t num_substeps;
    uint32_t worker_index;               // for per-worker scratch
    uint32_t detect_self_collisions;     // this substep runs self-collision init (NumSelfCollisionSubsteps)
};

}  // namespace cloth
}  // namespace ages

#endif  // AGES_CLOTH_PARTICLES_HPP
