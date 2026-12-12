// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/PBDCollisionConstraints.h,
//           Collision/CollisionConstraintAllocator.h, Island/IslandManager.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: the constraint allocator and the persistent island graph become a pool of
// constraint records, a key-sorted index and per-step island arrays (islands are
// rebuilt by union-find each step; only each body's sleep counters persist).
#ifndef AGES_PHYS_EPIC_COLLISION_STATE_HPP
#define AGES_PHYS_EPIC_COLLISION_STATE_HPP

#include "constraint.hpp"
#include "solver_api.hpp"

namespace ages {
namespace phys {

struct Island {
    uint32_t body_begin, body_count;               // into island_bodies (ascending slot)
    uint32_t constraint_begin, constraint_count;   // into island_constraints (level, sort_key)
    uint32_t joint_begin, joint_count;             // into island_joints
    uint32_t awake;
    uint32_t may_sleep;                            // no moving kinematic touches it
};

struct CollisionState {
    Host host;
    Array<Constraint> pool;
    Array<uint32_t> free_list;
    Array<uint32_t> order;       // live constraints, sorted by key
    uint64_t next_sort_key = 0;
    uint32_t substep = 0;        // index of the running substep

    // ---- per step, not saved ----
    Array<uint64_t> pairs;       // broadphase pairs (2 per pair)
    Array<uint8_t> pair_scratch;
    Array<uint32_t> new_order;
    Array<uint32_t> work;        // constraints to run narrowphase on, in key order
    Array<AABB3> shape0_bounds;  // per slot: world bounds of shape 0 at the predicted pose
    Array<uint32_t> shape0_stamp; // per slot: bounds_stamp when shape0_bounds was filled
    uint32_t bounds_stamp = 0;
    Array<uint8_t> contact_scratch;

    Array<uint32_t> parent;      // union-find over body slots
    Array<uint32_t> island_of;   // per slot, kNoBody
    Array<Island> islands;
    Array<uint32_t> island_bodies;
    Array<IslandConstraintRef> island_constraints;
    Array<IslandConstraintRef> island_joints;
    Array<uint32_t> local_of;    // per slot: index of the body inside its island
    Array<uint32_t> graph_work;  // adjacency and queue of the level walk
    Array<uint64_t> sort_keys;
    Array<uint32_t> sleeping;    // slots to put to sleep after positions are updated

    // ---- solver scratch ----
    Array<SolverBodyState> solver_states;
    Array<uint32_t> solver_slots;
    Array<uint32_t> solver_stamp;
    Array<int32_t> solver_index;
    Array<uint8_t> contact_solvers;   // ContactSolver records
    // wavefront fan-out of one big island group (solve.cpp)
    Array<uint32_t> wave_last;        // per body slot: wave of its latest contact
    Array<uint32_t> wave_of;          // per contact of the group
    Array<uint32_t> wave_count;       // contacts per wave, then wave offsets
    Array<IslandConstraintRef> wave_refs;
    Array<uint32_t> phase_words;      // phase table and its claim/done counters
};

inline bool body_is_active(const World& world, uint32_t slot)
{
    return world.is_awake(slot) || (!world.is_disabled(slot) && world.is_moving_kinematic(slot));
}

// midphase.cpp: broadphase, filtering, constraint set and narrowphase of a substep.
ages_result collision_detect(World& world, Real dt);
// Frees a constraint record; sends END if it was touching.
void constraint_release(World& world, uint32_t index);
uint32_t constraint_allocate(CollisionState& state);   // kNoBody on out of memory

// events: touching state of one constraint after the solve (or when dropped).
void constraint_update_touching(World& world, Constraint& c);
void constraint_end_touching(World& world, Constraint& c);

// islands.cpp
ages_result islands_build(World& world);
// Sleep metrics and decisions; bodies are put to sleep by islands_apply_sleep.
void islands_update_sleep(World& world, Real dt);
void islands_apply_sleep(World& world);

// solve.cpp
ages_result solve_islands(World& world, Real dt);

}  // namespace phys
}  // namespace ages

#endif
