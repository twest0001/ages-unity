// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Evolution/SolverBody.h,
//           Evolution/SolverConstraintContainer.h, Evolution/SolverBodyContainer.h,
//           Island/IslandManager.h (FPBDIslandConstraint), Evolution/IterationSettings.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ages_phys internal contract (lead-owned): the seam between Track B (evolution,
// islands, island-group solve, collisions) and Track C (joints). ADAPT: the virtual
// FConstraintContainerSolver becomes ConstraintContainerOps, a plain table of function
// pointers; B's island group solver calls every registered container through it in
// the 5.9 order (gather, pre-apply, position/velocity/projection iterations, scatter).
#ifndef AGES_PHYS_SOLVER_HPP
#define AGES_PHYS_SOLVER_HPP

#include "ages/phys/math.hpp"

namespace ages {
namespace phys {

using SolverReal = RealSingle;   // FSolverReal
using SolverVec3 = Vec3f;        // FSolverVec3

struct SolverMatrix33 { SolverReal m[3][3]; };   // FSolverMatrix33

// FSolverBody::FState: the per-step solver copy of one rigid body.
struct SolverBodyState {
    SolverVec3 dp;               // net position delta from constraints
    SolverVec3 dq;               // net rotation delta from constraints
    SolverVec3 v;                // world CoM velocity
    SolverVec3 w;                // world angular velocity
    SolverMatrix33 inv_i;        // world inverse inertia
    Rotation3 ro_m;              // actor-space rotation of mass
    Rotation3 r;                 // world rotation of mass at sub-step start
    Rotation3 q;                 // predicted world rotation of mass
    Vec3 co_m;                   // actor-space centre of mass
    Vec3 x;                      // world CoM at sub-step start
    Vec3 p;                      // predicted world CoM
    SolverVec3 inv_i_local;      // diagonal local inverse inertia
    SolverReal inv_m;
    SolverVec3 cp;               // position correction (no velocity)
    SolverVec3 cq;               // rotation correction (no velocity)
    int32_t level;               // distance to a kinematic body through contacts (shock propagation)
};

// FConstraintSolverBody: a body as one constraint sees it (scales for shock
// propagation and mass conditioning).
struct ConstraintSolverBody {
    SolverBodyState* body;       // null = static/kinematic dummy
    SolverReal inv_m_scale;
    SolverReal inv_i_scale;
    SolverReal shock_propagation_scale;
    SolverReal _pad0;
};

// Body indices handed to containers: B's FSolverBodyContainer slot for a particle.
// Track C resolves a joint's two bodies to slots once per step through this table.
struct SolverBodyContainer;
int32_t solver_body_find_or_add(SolverBodyContainer& container, uint32_t body_slot);   // Track B
SolverBodyState* solver_body_get(SolverBodyContainer& container, int32_t index);       // Track B

// TIterationSettings
struct IterationSettings {
    int32_t num_position_iterations;
    int32_t num_velocity_iterations;
    int32_t num_projection_iterations;
    int32_t _pad0;
};

// An island's constraint as the island graph stores it (FPBDIslandConstraint): the
// container that owns it and the container-local index.
struct IslandConstraintRef {
    uint32_t container_id;
    uint32_t index;
};

// FConstraintContainerSolver as a function table. `self` is the container solver
// instance for one island group (B creates one per group per container kind).
// Ranges [begin, end) index the constraints added to that group, as in 5.9.
struct ConstraintContainerOps {
    uint32_t container_id;   // B assigns: 0 = collisions, 1 = joints
    uint32_t _pad0;
    void (*reset)(void* self, int32_t max_constraints);
    int32_t (*num_constraints)(const void* self);
    void (*add_constraints)(void* self, const IslandConstraintRef* constraints, int32_t count);
    void (*add_bodies)(void* self, SolverBodyContainer& bodies);
    void (*gather_input)(void* self, Real dt, int32_t begin, int32_t end);
    void (*scatter_output)(void* self, Real dt, int32_t begin, int32_t end);
    void (*pre_apply_position)(void* self, Real dt, int32_t begin, int32_t end);      // may be null
    void (*pre_apply_velocity)(void* self, Real dt, int32_t begin, int32_t end);      // may be null
    void (*pre_apply_projection)(void* self, Real dt, int32_t begin, int32_t end);    // may be null
    void (*apply_position)(void* self, Real dt, int32_t it, int32_t num_its, int32_t begin, int32_t end);
    void (*apply_velocity)(void* self, Real dt, int32_t it, int32_t num_its, int32_t begin, int32_t end);
    void (*apply_projection)(void* self, Real dt, int32_t it, int32_t num_its, int32_t begin, int32_t end);
};

}  // namespace phys
}  // namespace ages

#endif  // AGES_PHYS_SOLVER_HPP
