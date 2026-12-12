// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Mover/Source/Mover/Public/{LayeredMove,MoveLibrary/MovementMixer}.h,
//   Public/MovementModeStateMachine.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The per-substep driver: layered moves, their mixing, and the movement modes.
#ifndef AGES_MOVE_EPIC_SIM_INTERNAL_HPP
#define AGES_MOVE_EPIC_SIM_INTERNAL_HPP

#include "epic/modes/modes.hpp"

namespace ages {
namespace move {
namespace sim {

// Layered moves of one substep.
struct MoveCtx {
    Ctx& ctx;
    const ages_move_common_settings& common;
    Shape shape;
    double now_ms;  // start of the substep
    float step_ms;
    float dt;
    Quat tick_orientation;  // the character's orientation when the tick began
};

// Residual velocity left by moves that ended.
struct Residual {
    bool apply = false;
    bool overridden = false;
    bool clamp_overridden = false;
    Vec3 velocity;
    float clamping = -1.0f;
};

struct LayeredResult {
    ProposedMove move;
    bool has_contributions = false;
    bool root_motion_override = false;  // an OverrideAll root motion move is in the mix
};

// Starts a queued layered move command. False when there is no room.
bool activate_move(const MoveCtx& m, const Command& command);
// Removes moves cancelled by tag or finished, gathering their residual velocity.
void cancel_moves_by_tag(Ctx& ctx, uint32_t tag, bool exact, Residual& residual);
void remove_finished_moves(const MoveCtx& m, bool keep_started_now, Residual& residual);
// Runs the active moves and mixes what they ask for.
void generate_layered_moves(const MoveCtx& m, bool first_pass, LayeredResult& out);
// Mixes the layered result into the mode's move.
void mix_proposed_moves(const Ctx& ctx, const LayeredResult& layered, ProposedMove& mode_move);
void apply_residual(const Residual& residual, ProposedMove& move);
bool validate_move_slot(const SetView& set, const MoveSlot& slot);
uint32_t move_kind_params_size(uint32_t kind);

}  // namespace sim
}  // namespace move
}  // namespace ages

#endif
