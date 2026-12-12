// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Mover/Source/Mover/Private/DefaultMovementSet/Modes/AsyncNavWalkingMode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Walking on the navigation mesh.
#include "epic/modes/modes.hpp"

namespace ages {
namespace move {
namespace sim {

constexpr float kNavSearchHeightScale = 0.5f;

void generate_nav_walking(ModeCtx& m, ProposedMove& out)
{
    Ctx& ctx = m.ctx;
    const ages_move_common_settings& common = m.common;
    const Vec3 up = ctx.up;
    const FullState& state = ctx.state;
    const Vec3 normal = state.blackboard.has_floor != 0u && state.blackboard.floor.walkable != 0u
                            ? state.blackboard.floor.hit.impact_normal
                            : up;
    const Vec3 input = world_input(ctx, ctx.args.input->move_input);
    const int32_t type = ctx.args.input->move_input_type;
    const Vec3 prior = plane_project(Vec3(state.sync.velocity), normal);

    float friction;
    if (input.size_squared() > 0.0f && !(prior.size_squared() > square(common.max_speed) * 1.01f))
        friction = common.ground_friction;
    else
        friction = (common.use_separate_braking_friction != 0u ? common.braking_friction : common.ground_friction) *
                   common.braking_friction_factor;

    const Vec3 in_plane = constrain_to_plane(direction_intent(input, type, common.max_speed), up, true);
    out.direction_intent = constrain_to_plane(in_plane, normal, true);
    out.has_direction_intent = !out.direction_intent.is_nearly_zero();

    VelocityParams p = {};
    p.initial_velocity = prior;
    p.direction_intent = in_plane;
    p.move_input = input;
    p.input_type = type;
    p.max_speed = common.max_speed;
    p.acceleration = common.acceleration;
    p.deceleration = common.deceleration;
    p.friction = friction;
    p.turning_boost = common.turning_boost;
    p.analog_speed_proportional = common.analog_speed_proportional != 0u;
    p.use_acceleration_for_velocity_move = common.use_acceleration_for_velocity_move != 0u;
    p.dt = m.dt;
    out.linear_velocity = constrain_to_plane(compute_velocity(p), normal, true);
    out.angular_velocity = compute_angular_velocity(state.sync.orientation, intended_orientation(m), m.dt, common.turning_rate);
}

static bool nav_project(Ctx& ctx, const Shape& shape, const Vec3& feet, Vec3& out)
{
    ages_move_query q;
    memset(&q, 0, sizeof(q));
    q.kind = AGES_MOVE_QUERY_NAV_PROJECT;
    q.start = feet;
    q.end = feet;
    q.rotation = ctx.space.make_frame(ctx.space.forward, ctx.up);
    // Search extent, positional (right, up, forward).
    q.box_half = ages_vec3{shape.radius * 2.0f, shape.half_height * 2.0f * kNavSearchHeightScale, shape.radius * 2.0f};  // AGES-AXIS-OK: positional extents
    const ages_move_query_result& result = ctx.queries.query(q);
    if ((result.flags & AGES_MOVE_RESULT_NAV_FOUND) == 0u) return false;
    out = result.hits[0].location;
    return true;
}

// Puts the feet on the level geometry under (or over) the navigation mesh, which
// is only an approximation of it.
static Vec3 project_to_geometry(ModeCtx& m, const Vec3& feet, const Vec3& target_feet)
{
    Ctx& ctx = m.ctx;
    const ages_move_nav_walking_settings& nav = settings_of<ages_move_nav_walking_settings>(m.mode);
    Blackboard& board = ctx.state.blackboard;
    const Vec3 up = ctx.up;
    const float total = m.shape.half_height * 2.0f;
    const float up_offset = total * max(0.0f, nav.projection_height_scale_up);
    const float down_offset = total * max(0.0f, nav.projection_height_scale_down);
    if (-(down_offset + up_offset) > -kSmallNumber) return target_feet;

    const Vec3 trace_start = target_feet + up * up_offset;
    const Vec3 trace_end = target_feet - up * down_offset;
    const bool same_trace = board.has_nav_floor != 0u && board.nav_floor.hit.trace_start == trace_start &&
                            board.nav_floor.hit.trace_end == trace_end;
    if (!same_trace) {
        board.nav_timer -= m.dt;
        if (board.nav_timer <= 0.0f || board.has_nav_floor == 0u) {
            Hit hit;
            const bool found = line_trace(ctx, trace_start, trace_end, hit);
            clear_floor(board.nav_floor);
            board.has_nav_floor = 0u;
            if (found && !hit.start_penetrating()) {
                board.nav_floor.blocking = 1u;
                board.nav_floor.walkable = 1u;
                board.nav_floor.line_trace = 1u;
                board.nav_floor.line_dist = abs((feet - hit.impact_point).dot(up));
                board.nav_floor.floor_dist = board.nav_floor.line_dist;
                board.nav_floor.hit = hit;
                board.has_nav_floor = 1u;
            }
            if (board.nav_timer <= 0.0f) {
                const float interval = max(0.0f, nav.projection_interval);
                board.nav_timer += interval;
                if (board.nav_timer < 0.0f) board.nav_timer = interval;
            }
        }
    }
    board.floor = board.nav_floor;
    board.has_floor = board.has_nav_floor;
    if (board.has_nav_floor == 0u) return target_feet;

    const Hit& hit = board.nav_floor.hit;
    const float current = feet.dot(up);
    float height = current;
    if (abs(current - hit.impact_point.dot(up)) > ctx.cm(0.01f)) {
        const Vec3 dir = trace_end - trace_start;
        const float denom = dir.dot(hit.impact_normal);
        Vec3 projected = hit.impact_point;
        if (abs(denom) > kSmallNumber)
            projected = trace_start + dir * ((Vec3(hit.impact_point) - trace_start).dot(hit.impact_normal) / denom);
        const float lo = trace_end.dot(up);
        const float hi = trace_start.dot(up);
        const float wanted = clamp(projected.dot(up), lo, hi);
        const float gap = wanted - current;
        const float interp = nav.projection_interp_speed <= 0.0f ? wanted
                             : current + gap * clamp(m.dt * nav.projection_interp_speed, 0.0f, 1.0f);
        height = clamp(interp, lo, hi);
    }
    return with_vertical(target_feet, up, height);
}

// The walking mode to leave the mesh for.
static uint32_t walking_mode(const ModeCtx& m)
{
    const SetView& set = *m.ctx.args.set;
    const int32_t ground = set.find_mode(m.common.ground_mode);
    if (ground >= 0 && set.modes[ground].kind == AGES_MOVE_MODE_WALKING) return m.common.ground_mode;
    for (uint32_t i = 0; i < set.mode_count; ++i)
        if (set.modes[i].kind == AGES_MOVE_MODE_WALKING) return set.modes[i].name_id;
    return 0;
}

void simulate_nav_walking(ModeCtx& m, const ProposedMove& move, ModeResult& out)
{
    Ctx& ctx = m.ctx;
    const ages_move_nav_walking_settings& nav = settings_of<ages_move_nav_walking_settings>(m.mode);
    const Shape shape = m.shape;
    const Vec3 up = ctx.up;
    Blackboard& board = ctx.state.blackboard;

    const Vec3 start = ctx.state.sync.position;
    const Quat start_rotation = ctx.state.sync.orientation;
    ctx.state.sync.move_direction_intent = move.direction_intent;
    ctx.state.sync.angular_velocity = move.angular_velocity;
    const Quat target_rotation = target_orientation(m, move.angular_velocity);
    const Vec3 feet = start - up * shape.half_height;
    const Vec3 delta = move.linear_velocity * m.dt;
    Vec3 target_feet = feet + delta;

    MoveRecord record;
    Vec3 location = start;
    Quat rotation = start_rotation;

    bool same = false;
    if (board.has_nav != 0u) {
        const Vec3 off = Vec3(board.nav_location) - feet;
        const float tolerance = ctx.cm(0.01f);
        if (nav.project_nav_mesh_walking != 0u)
            same = plane_project(off, up).size_squared() <= square(tolerance) &&
                   abs(off.dot(up)) < shape.half_height * 2.0f * nav.projection_height_scale_down;
        else
            same = off.is_nearly_zero(tolerance);
    }

    Vec3 destination = board.nav_location;
    if (!(same && delta.is_nearly_zero(ctx.cm(kKindaSmallNumber)))) {
        if (same && nav.project_nav_mesh_walking != 0u)
            target_feet = with_vertical(target_feet, up, Vec3(board.nav_location).dot(up));
        if (!nav_project(ctx, shape, target_feet, destination)) {
            board.has_nav = 0u;
            if (nav.off_nav_mesh == AGES_MOVE_OFF_NAV_SWITCH_TO_WALKING) {
                const uint32_t walking = walking_mode(m);
                if (walking != 0u) {
                    out.next_mode = walking;
                    out.remaining_ms = m.step_ms;
                }
            } else if (nav.off_nav_mesh == AGES_MOVE_OFF_NAV_MOVE_WITHOUT_NAV) {
                location = start + delta;
                rotation = target_rotation;
                record.append(delta, true);
            } else if (nav.off_nav_mesh == AGES_MOVE_OFF_NAV_ROTATE_ONLY) {
                rotation = target_rotation;
            }
            clear_base(ctx.state);
            ctx.state.sync.position = location;
            ctx.state.sync.orientation = rotation;
            ctx.state.sync.velocity = record.relevant / m.dt;
            return;
        }
        board.nav_location = destination;
        board.has_nav = 1u;
    }

    Vec3 new_feet = with_vertical(target_feet, up, destination.dot(up));
    if (nav.project_nav_mesh_walking != 0u) {
        new_feet = project_to_geometry(m, feet, new_feet);
    } else {
        invalidate_floor(ctx.state);
    }
    const Vec3 adjusted = new_feet - feet;
    if (!adjusted.is_nearly_zero(ctx.cm(kKindaSmallNumber))) {
        location = start + adjusted;
        record.append(adjusted, true);
    }
    rotation = target_rotation;

    clear_base(ctx.state);
    ctx.state.sync.position = location;
    ctx.state.sync.orientation = rotation;
    ctx.state.sync.velocity = record.relevant / m.dt;
}

}  // namespace sim
}  // namespace move
}  // namespace ages
