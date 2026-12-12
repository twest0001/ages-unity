// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The Track C joint seam: everything Track B's plugin table, world step and state
// code call. B owns World; C owns JointSet (one per world, held by B as a pointer).
// B resolves ctx and world handles and passes references; every other argument is
// validated here.
#ifndef AGES_PHYS_SRC_JOINTS_API_HPP
#define AGES_PHYS_SRC_JOINTS_API_HPP

#include "ages/ages_phys.h"
#include "ages/core/array.hpp"
#include "ages/core/blob.hpp"
#include "ages/core/handle_pool.hpp"
#include "ages/phys/joint_settings.hpp"
#include "ages/phys/solver.hpp"

namespace ages {
namespace phys {

struct World;      // Track B, src/world.hpp

constexpr uint32_t kJointNoBody = 0xFFFFFFFFu;   // body slot of the world (null body1)

// ---- storage (Track C; shared by src/joints_api.cpp and epic/joint) ---------------

constexpr uint32_t kJointDisabled = 1;          // AGES_PHYS_JOINT_DISABLED, or broken
constexpr uint32_t kJointBroken = 2;
constexpr uint32_t kJointBreakPending = 4;      // JOINT_BROKEN not yet sent
constexpr uint32_t kJointViolatePending = 8;    // JOINT_VIOLATION not yet sent

struct Joint {
    JointSettings settings;       // sanitized, internal units; plasticity moves its drive targets
    uint64_t body0;               // child (body handle id)
    uint64_t body1;               // parent, 0 = world
    uint64_t user;
    uint32_t flags;               // kJoint*
    uint32_t _pad0;
    Vec3 linear_impulse;          // last solved substep, on body0, world axes
    Vec3 angular_impulse;
};

// One per world. `joints` is indexed by handle slot; that slot is also the
// container-local constraint index.
struct JointSet {
    Host host;
    HandlePool pool;
    Array<Joint> joints;
    // Sorted (low body slot << 32 | high) of every unbroken joint with collision off
    // between two bodies; one entry per joint.
    Array<uint64_t> no_collide;
};

// ---- lifecycle (MAIN) ------------------------------------------------------------
JointSet* joints_new(const ages_host_api* host);   // null on out of memory
void joints_delete(JointSet* set);                 // nullptr is allowed

// ---- ABI entries (B's table forwards) --------------------------------------------
ages_result joints_create(JointSet& set, World& world, const ages_phys_joint_desc* desc, ages_phys_joint* out_joint);
ages_result joints_destroy(JointSet& set, World& world, ages_phys_joint joint);
ages_result joints_set(JointSet& set, World& world, ages_phys_joint joint, const ages_phys_joint_desc* desc);
ages_result joints_set_targets(JointSet& set, World& world, const ages_phys_joint_target* targets, uint32_t count);
ages_result joints_get_state(const JointSet& set, const World& world, const ages_phys_joint* joints, uint32_t count,
                             ages_phys_joint_state* out_states);   // READ

// ---- world hooks (MAIN) ----------------------------------------------------------
// Destroys every joint attached to the body, without events (bodies_destroy).
void joints_on_body_destroyed(JointSet& set, World& world, uint32_t body_slot);
// world_shift_origin: moves the world-space frame of joints attached to the world.
void joints_shift_origin(JointSet& set, const Vec3& offset_internal);
uint32_t joints_count(const JointSet& set);   // live joints (world_stats)

// ---- step ------------------------------------------------------------------------
// Broadphase filter: true when an enabled joint with collision off joins the two bodies.
bool joints_collision_disabled(const JointSet& set, uint32_t body_slot0, uint32_t body_slot1);

// Inertia conditioning (5.9 CalculateCoMConstraintExtents): grows io_extents by the
// absolute joint arms of the body's joints whose linear part is not free, in the
// body's centre-of-mass frame (co_m, ro_m: actor space).
void joints_conditioning_extents(const JointSet& set, uint32_t body_slot, const Vec3& co_m, const Rotation3& ro_m,
                                 Vec3& io_extents);

// Island graph. Container-local indices are stable for a joint's life and are what
// IslandConstraintRef.index holds. Walk 0..joints_index_count()-1.
struct JointEdge {
    uint32_t body_slot0;   // child
    uint32_t body_slot1;   // parent, kJointNoBody = world
    bool enabled;          // false when broken or disabled: keep it out of the graph
};
uint32_t joints_index_count(const JointSet& set);
bool joints_edge(const JointSet& set, uint32_t index, JointEdge& out);   // false: free index

// Island-group solve (container id 1). One container solver per island group; B
// creates them on MAIN and calls every op through the table. add_bodies() asks B's
// solver_body_find_or_add for each dynamic or kinematic body slot; a world parent
// needs no solver body. reset() sizes its arrays on the calling thread.
const ConstraintContainerOps* joints_container_ops();
void* joints_solver_new(JointSet& set, World& world);
void joints_solver_delete(void* solver);

// Step 10 (MAIN, after the join): break and violation events of the substep, in joint
// index order. Calls emit once per event and clears them.
struct JointEventSink {
    void* user;
    void (*emit)(void* user, int32_t kind /* AGES_PHYS_EVENT_JOINT_* */, ages_phys_joint joint,
                 uint32_t body_slot0, uint32_t body_slot1);
};
void joints_collect_events(JointSet& set, JointEventSink& sink);

// ---- debug snapshot (READ) -------------------------------------------------------
// Fills as many entries of `joints` (ages_phys_debug_joint) as fit; returns the total.
uint64_t joints_debug(const JointSet& set, const World& world, const ages_view* joints);

// ---- hot-swap state (PJNT) -------------------------------------------------------
// B opens the PJNT chunk and calls these once per world, in world id order, writing
// the world handle itself. Joints name bodies by handle, so PBDY loads first.
bool joints_save(const JointSet& set, const World& world, BlobWriter& writer);
ages_result joints_load(JointSet& set, World& world, BlobReader& reader);

}  // namespace phys
}  // namespace ages

#endif  // AGES_PHYS_SRC_JOINTS_API_HPP
