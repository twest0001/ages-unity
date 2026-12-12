// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Mover/Source/Mover/Public/MoverDataModelTypes.h, Public/MoveLibrary/{FloorQueryUtils,BasedMovementUtils}.h,
//   Public/{LayeredMove,MovementModifier,MovementModeStateMachine}.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The full per-tick state of one character: a POD with no pointers and no
// implicit padding (state blobs are compared byte for byte).
#ifndef AGES_MOVE_EPIC_SIM_STATE_HPP
#define AGES_MOVE_EPIC_SIM_STATE_HPP

#include "src/sim/sim_api.hpp"

namespace ages {
namespace move {
namespace sim {

constexpr uint32_t kSimStateVersion = 1u;

// A collision hit plus the trace it came from.
struct Hit {
    uint32_t flags;  // AGES_MOVE_HIT_*
    float time;
    float penetration_depth;
    float walkable_slope_cos;
    uint32_t surface;
    uint32_t _pad0;
    uint64_t body;
    Vec3 location, normal, impact_point, impact_normal, trace_start, trace_end;

    bool blocking() const { return (flags & AGES_MOVE_HIT_BLOCKING) != 0u; }
    bool start_penetrating() const { return (flags & AGES_MOVE_HIT_START_PENETRATING) != 0u; }
    bool valid_blocking() const { return blocking() && !start_penetrating(); }
};
static_assert(sizeof(Hit) == 104, "Hit has no padding");

struct FloorResult {
    uint32_t blocking;
    uint32_t walkable;
    uint32_t line_trace;
    uint32_t _pad0;
    float floor_dist;
    float line_dist;
    Hit hit;
};
static_assert(sizeof(FloorResult) == 128, "FloorResult has no padding");

// The dynamic body a character stands on, as last captured.
struct BaseInfo {
    uint64_t body;  // 0 = none
    uint32_t bone;
    uint32_t _pad0;
    ages_quat rotation;
    ages_vec3 position;
    ages_vec3 contact_local;
    ages_vec3 world_offset;
    uint32_t _pad1;
};
static_assert(sizeof(BaseInfo) == 72, "BaseInfo has no padding");

// What one tick leaves for the next, besides the sync state. It is part of the
// state, so it rolls back with it.
struct Blackboard {
    uint32_t has_floor;
    uint32_t has_nav;        // nav_location is valid
    uint32_t has_nav_floor;
    float nav_timer;
    ages_vec3 nav_location;
    uint32_t _pad0;
    FloorResult floor;
    FloorResult nav_floor;
    BaseInfo base;
};
static_assert(sizeof(Blackboard) == 32 + 2 * 128 + 72, "Blackboard has no padding");

// Bytes of a layered move's params struct that follow its size and version.
constexpr uint32_t kMoveParamBytes = 96;

struct MoveSlot {
    double start_ms;      // simulation time it started
    double last_jump_ms;  // multi-jump
    uint32_t id, kind, tag;
    uint32_t forced_end;  // the move ended itself
    int32_t jumps_remaining;
    uint32_t _pad0;
    alignas(8) uint8_t params[kMoveParamBytes];  // the kind's params struct from `common` on
};
static_assert(sizeof(MoveSlot) == 40 + kMoveParamBytes, "MoveSlot has no padding");

struct ModifierSlot {
    uint32_t id, kind, tag;
    int32_t stance;
};
static_assert(sizeof(ModifierSlot) == 16, "ModifierSlot has no padding");

struct FullState {
    ages_move_sync_state sync;
    ages_move_capsule capsule;  // as it is now (crouched or not)
    uint32_t move_count;
    uint32_t modifier_count;
    uint32_t next_sim_id;
    uint32_t _pad0;
    Blackboard blackboard;
    MoveSlot moves[AGES_MOVE_MAX_LAYERED_MOVES];
    ModifierSlot modifiers[AGES_MOVE_MAX_MODIFIERS];
};
static_assert(sizeof(FullState) == 144 + sizeof(Blackboard) + AGES_MOVE_MAX_LAYERED_MOVES * sizeof(MoveSlot) +
                                       AGES_MOVE_MAX_MODIFIERS * sizeof(ModifierSlot),
              "FullState has no padding");

}  // namespace sim
}  // namespace move
}  // namespace ages

#endif
