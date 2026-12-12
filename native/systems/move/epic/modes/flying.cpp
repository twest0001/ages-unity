// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Mover/Source/Mover/Private/DefaultMovementSet/Modes/AsyncFlyingMode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Flying.
#include "epic/modes/modes.hpp"

namespace ages {
namespace move {
namespace sim {

void generate_flying(ModeCtx& m, ProposedMove& out)
{
    free_move(m, m.ctx.state.sync.velocity, constrained_move_input(m.ctx), m.common.deceleration, out);
}

void simulate_flying(ModeCtx& m, const ProposedMove& move, ModeResult& out)
{
    (void)out;
    Ctx& ctx = m.ctx;
    const Shape shape = m.shape;
    const Vec3 start = ctx.state.sync.position;
    const Quat start_rotation = ctx.state.sync.orientation;
    invalidate_floor(ctx.state);
    clear_base(ctx.state);
    ctx.state.sync.move_direction_intent = move.direction_intent;
    ctx.state.sync.angular_velocity = move.angular_velocity;
    const Quat target_rotation = target_orientation(m, move.angular_velocity);
    const Vec3 delta = move.linear_velocity * m.dt;

    MoveRecord record;
    Vec3 location = start;
    Quat rotation = start_rotation;
    if (!delta.is_nearly_zero(ctx.cm(kKindaSmallNumber)) || rotations_differ(start_rotation, target_rotation)) {
        Hit hit;
        test_depenetrating_move(ctx, shape, start, start + delta, start_rotation, hit, record);
        location = location_at(hit, hit.time);
        rotation = slerp(start_rotation, target_rotation, hit.time);
        if (hit.valid_blocking()) {
            emit_impact(ctx, hit, delta);
            const float slid = test_sliding_move(ctx, shape, delta, location, target_rotation, hit, record);
            if (slid > 0.0f) location = location_at(hit, hit.time);
            rotation = slerp(rotation, target_rotation, slid);
        }
    }

    if (settings_of<ages_move_flying_settings>(m.mode).respect_distance_over_walkable_surfaces != 0u) {
        const FloorParams params = floor_params(m.common);
        FloorResult floor;
        find_floor(ctx, params, shape, location, floor);
        MoveRecord uncounted = record;
        location = adjust_to_floor(ctx, shape, location, rotation, params.max_walk_slope_cos, true, floor, uncounted);
    }

    ctx.state.sync.position = location;
    ctx.state.sync.orientation = rotation;
    ctx.state.sync.velocity = record.relevant / m.dt;
}

}  // namespace sim
}  // namespace move
}  // namespace ages
