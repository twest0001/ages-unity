// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Mover/Source/Mover/Public/{MovementMode,MoverSimulationTypes}.h,
//   Public/MoveLibrary/MovementUtilsTypes.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// What a movement mode takes and produces.
#ifndef AGES_MOVE_EPIC_MODES_HPP
#define AGES_MOVE_EPIC_MODES_HPP

#include "epic/lib/lib.hpp"

namespace ages {
namespace move {
namespace sim {

// The move a mode (or a layered move) asks for.
struct ProposedMove {
    uint32_t preferred_mode = 0;
    bool has_direction_intent = false;
    int32_t mix_mode = AGES_MOVE_MIX_ADDITIVE_VELOCITY;
    Vec3 direction_intent;
    Vec3 linear_velocity;
    Vec3 angular_velocity;
};

// One substep of one mode. The starting state is ctx.state.sync as the previous
// substep left it; simulate writes the result back into it.
struct ModeCtx {
    Ctx& ctx;
    const ModeView& mode;
    const ages_move_common_settings& common;  // effective (crouched speeds applied)
    Shape shape;
    float step_ms;
    float dt;
};

struct ModeResult {
    uint32_t next_mode = 0;     // mode name id, 0 = stay
    float remaining_ms = 0.0f;  // time not consumed
};

template <class S>
const S& settings_of(const ModeView& mode)
{
    return *static_cast<const S*>(mode.settings);
}

// A vector of the input in world space (it may be given in a base's frame).
Vec3 world_input(const Ctx& ctx, const Vec3& v);
// The input's move vector, in world space, kept in the planar constraint.
Vec3 constrained_move_input(const Ctx& ctx);
// The orientation the input asks for.
Quat intended_orientation(const ModeCtx& m);
// The orientation at the end of a step turning at `angular_velocity`.
Quat target_orientation(const ModeCtx& m, const Vec3& angular_velocity);
// Free (air) control: velocity from input, with the angular velocity.
void free_move(const ModeCtx& m, const Vec3& prior_velocity, const Vec3& move_input, float deceleration, ProposedMove& out);
void invalidate_floor(FullState& state);

void generate_walking(ModeCtx& m, ProposedMove& out);
void simulate_walking(ModeCtx& m, const ProposedMove& move, ModeResult& out);
void generate_falling(ModeCtx& m, ProposedMove& out);
void simulate_falling(ModeCtx& m, const ProposedMove& move, ModeResult& out);
void generate_flying(ModeCtx& m, ProposedMove& out);
void simulate_flying(ModeCtx& m, const ProposedMove& move, ModeResult& out);
void generate_nav_walking(ModeCtx& m, ProposedMove& out);
void simulate_nav_walking(ModeCtx& m, const ProposedMove& move, ModeResult& out);

}  // namespace sim
}  // namespace move
}  // namespace ages

#endif
