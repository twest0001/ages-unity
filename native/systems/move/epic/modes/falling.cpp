// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Mover/Source/Mover/Private/DefaultMovementSet/Modes/AsyncFallingMode.cpp,
//   Private/MoveLibrary/AirMovementUtils.cpp (controlled free move)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Falling: air control, gravity, terminal speeds, landing.
#include "epic/modes/modes.hpp"

namespace ages {
namespace move {
namespace sim {

void free_move(const ModeCtx& m, const Vec3& prior_velocity, const Vec3& move_input, float deceleration, ProposedMove& out)
{
    const ages_move_common_settings& common = m.common;
    const int32_t type = m.ctx.args.input->move_input_type;
    out.direction_intent = direction_intent(move_input, type, common.max_speed);
    out.has_direction_intent = !out.direction_intent.is_nearly_zero();

    VelocityParams p = {};
    p.initial_velocity = prior_velocity;
    p.direction_intent = move_input;
    p.move_input = move_input;
    p.input_type = type;
    p.max_speed = common.max_speed;
    p.acceleration = common.acceleration;
    p.deceleration = deceleration;
    p.friction = 0.0f;
    p.turning_boost = common.turning_boost;
    p.analog_speed_proportional = common.analog_speed_proportional != 0u;
    p.use_acceleration_for_velocity_move = common.use_acceleration_for_velocity_move != 0u;
    p.dt = m.dt;
    out.linear_velocity = compute_velocity(p);
    out.angular_velocity =
        compute_angular_velocity(m.ctx.state.sync.orientation, intended_orientation(m), m.dt, common.turning_rate);
}

void generate_falling(ModeCtx& m, ProposedMove& out)
{
    Ctx& ctx = m.ctx;
    const ages_move_falling_settings& falling = settings_of<ages_move_falling_settings>(m.mode);
    const Vec3 up = ctx.up;
    const Vec3 start_velocity = ctx.state.sync.velocity;
    const Vec3 start_horizontal = plane_project(start_velocity, up);

    Vec3 input = plane_project(constrained_move_input(ctx) * falling.air_control_percentage, up);

    // Do not steer up a surface that cannot be walked on.
    const FloorResult& last = ctx.state.blackboard.floor;
    if (ctx.state.blackboard.has_floor != 0u && last.hit.valid_blocking() && last.hit.normal.dot(up) > kVerticalSlopeDot &&
        last.walkable == 0u && input.dot(last.hit.normal) < 0.0f)
        input = plane_project(input, plane_project(last.hit.normal, up).safe_normal());

    float deceleration = falling.falling_deceleration;
    if (input.dot(start_velocity) > 0.0f && start_horizontal.size() >= falling.terminal_movement_plane_speed)
        deceleration = falling.over_terminal_speed_falling_deceleration;
    free_move(m, start_horizontal, input, deceleration, out);

    const Vec3 with_gravity = start_velocity + ctx.args.gravity * m.dt;
    const float speed_up = with_gravity.dot(up);
    float vertical = speed_up;
    if (abs(speed_up) > falling.terminal_vertical_speed) {
        const float sign = speed_up < 0.0f ? -1.0f : 1.0f;
        if (falling.should_clamp_terminal_vertical_speed != 0u) {
            vertical = sign * falling.terminal_vertical_speed;
        } else {
            const float desired = abs(falling.terminal_vertical_speed - abs(speed_up)) / m.dt;
            vertical = speed_up - sign * min(desired, falling.vertical_falling_deceleration) * m.dt;
        }
    }
    out.linear_velocity = with_vertical(out.linear_velocity, up, vertical);
}

static void capture(ModeCtx& m, const Vec3& location, const Quat& rotation, const FloorResult& landing,
                    const MoveRecord& record, float used_seconds, bool suppress_velocity, ModeResult& out)
{
    Ctx& ctx = m.ctx;
    FullState& state = ctx.state;
    const ages_move_falling_settings& falling = settings_of<ages_move_falling_settings>(m.mode);

    out.remaining_ms = m.dt - used_seconds >= 0.0001f ? (1.0f - used_seconds / m.dt) * m.dt * 1000.0f : 0.0f;
    Vec3 velocity;
    if (!suppress_velocity) {
        if (used_seconds <= kSmallNumber)
            velocity = state.sync.velocity;
        else
            velocity = record.relevant / used_seconds;
    }

    BaseInfo base;
    memset(&base, 0, sizeof(base));
    bool on_base = false;
    if (landing.walkable != 0u) {  // landed
        velocity = falling.cancel_vertical_speed_on_landing != 0u ? constrain_to_plane(velocity, ctx.up, false)
                                                                  : plane_project(velocity, landing.hit.normal);
        out.next_mode = m.common.ground_mode;
        state.blackboard.floor = landing;
        state.blackboard.has_floor = 1u;
        on_base = base_from_floor(ctx, landing, location, base);
    }
    clear_base(state);
    if (on_base) {
        state.blackboard.base = base;
        state.sync.base_body = base.body;
        state.sync.base_bone = base.bone;
        state.sync.base_rotation = base.rotation;
        state.sync.base_position = base.position;
    }
    state.sync.position = location;
    state.sync.orientation = rotation;
    state.sync.velocity = velocity;
}

void simulate_falling(ModeCtx& m, const ProposedMove& move, ModeResult& out)
{
    Ctx& ctx = m.ctx;
    const FloorParams params = floor_params(m.common);
    const Shape shape = m.shape;
    const float cos_limit = params.max_walk_slope_cos;

    const Vec3 start = ctx.state.sync.position;
    const Quat start_rotation = ctx.state.sync.orientation;
    invalidate_floor(ctx.state);
    ctx.state.sync.move_direction_intent = move.direction_intent;
    ctx.state.sync.angular_velocity = move.angular_velocity;
    const Quat target_rotation = target_orientation(m, move.angular_velocity);
    const Vec3 delta = move.linear_velocity * m.dt;
    const Vec3 target = start + delta;

    MoveRecord record;
    FloorResult landing;
    clear_floor(landing);
    float used = 0.0f;
    Hit hit;
    test_depenetrating_move(ctx, shape, start, target, start_rotation, hit, record);
    Vec3 location = location_at(hit, hit.time);
    Quat rotation = slerp(start_rotation, target_rotation, hit.time);

    if (hit.valid_blocking()) {
        used += hit.time * (1.0f - used);
        if (is_valid_landing_spot(ctx, params, shape, location, hit, landing)) {
            location = adjust_to_floor(ctx, shape, location, rotation, cos_limit, true, landing, record);
            capture(m, location, rotation, landing, record, m.dt * used, false, out);
            return;
        }
        clear_floor(landing);
        landing.hit = hit;
        ctx.state.blackboard.floor = landing;  // remembered for air control against it
        ctx.state.blackboard.has_floor = 1u;
        emit_impact(ctx, hit, delta);

        const float slid =
            test_falling_slide(ctx, params, shape, target - start, location, target_rotation, hit, landing, record);
        if (slid > 0.0f) {
            location = location_at(hit, hit.time);
            rotation = slerp(rotation, target_rotation, slid);
            used += slid * (1.0f - used);
            if (landing.walkable != 0u)
                location = adjust_to_floor(ctx, shape, location, rotation, cos_limit, true, landing, record);
        }
    } else {
        used = 1.0f;
    }

    // Barely moved: if it is resting just above walkable floor, that is a landing.
    if (used <= kKindaSmallNumber && landing.walkable == 0u) {
        FloorResult floor;
        find_floor(ctx, params, shape, location, floor);
        const float dist = floor.line_trace != 0u ? floor.line_dist : floor.floor_dist;
        if (floor.walkable != 0u && dist <= ctx.cm(kMaxFloorDistCm)) {
            location = adjust_to_floor(ctx, shape, location, rotation, cos_limit, true, floor, record);
            landing = floor;
        } else {
            clear_floor(landing);
            used = 1.0f;
        }
    }
    const bool suppress = used <= kKindaSmallNumber && landing.walkable != 0u;
    capture(m, location, rotation, landing, record, m.dt * used, suppress, out);
}

}  // namespace sim
}  // namespace move
}  // namespace ages
