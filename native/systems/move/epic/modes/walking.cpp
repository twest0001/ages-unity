// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Mover/Source/Mover/Private/DefaultMovementSet/Modes/AsyncWalkingMode.cpp,
//   Private/MoveLibrary/GroundMovementUtils.cpp (controlled ground move)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Walking.
#include "epic/modes/modes.hpp"

namespace ages {
namespace move {
namespace sim {

Vec3 world_input(const Ctx& ctx, const Vec3& v)
{
    const ages_move_input& input = *ctx.args.input;
    if ((input.flags & AGES_MOVE_INPUT_USING_BASE) != 0u && input.base_body != 0u) {
        const ages_move_body_pose* pose = ctx.args.find_body(input.base_body);
        if (pose) return Quat(pose->rotation).rotate(v);
    }
    return v;
}

Vec3 constrained_move_input(const Ctx& ctx)
{
    const Vec3 input = world_input(ctx, ctx.args.input->move_input);
    return ctx.planar() ? constrain_to_plane(input, ctx.args.plane_normal, true) : input;
}

Quat intended_orientation(const ModeCtx& m)
{
    const Ctx& ctx = m.ctx;
    const Quat current = ctx.state.sync.orientation;
    const Vec3 intent = world_input(ctx, ctx.args.input->orientation_intent);
    if (intent.is_nearly_zero())
        return m.common.should_remain_vertical != 0u ? ctx.space.upright(current) : current;
    const Vec3 dir = intent.safe_normal();
    return m.common.should_remain_vertical != 0u ? ctx.space.make_frame(dir, ctx.up) : ctx.space.make_frame_forward(dir, ctx.up);
}

Quat target_orientation(const ModeCtx& m, const Vec3& angular_velocity)
{
    const Quat start = m.ctx.state.sync.orientation;
    const Quat target = apply_angular_velocity(start, angular_velocity, m.dt);
    return m.common.should_remain_vertical != 0u ? m.ctx.space.upright(target) : target;
}

void invalidate_floor(FullState& state)
{
    state.blackboard.has_floor = 0u;
    clear_floor(state.blackboard.floor);
}

// The floor the mode last stood on, found again if it was thrown away.
static FloorResult starting_floor(ModeCtx& m, const FloorParams& params)
{
    if (m.ctx.state.blackboard.has_floor != 0u) return m.ctx.state.blackboard.floor;
    FloorResult floor;
    find_floor(m.ctx, params, m.shape, m.ctx.state.sync.position, floor);
    return floor;
}

void generate_walking(ModeCtx& m, ProposedMove& out)
{
    Ctx& ctx = m.ctx;
    const ages_move_common_settings& common = m.common;
    const FloorResult floor = starting_floor(m, floor_params(common));
    const Vec3 up = ctx.up;
    const Vec3 normal = floor.walkable != 0u ? floor.hit.impact_normal : up;

    const Vec3 input = constrained_move_input(ctx);
    const int32_t type = ctx.args.input->move_input_type;
    const Vec3 prior = plane_project(Vec3(ctx.state.sync.velocity), normal);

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
    out.angular_velocity = compute_angular_velocity(ctx.state.sync.orientation, intended_orientation(m), m.dt, common.turning_rate);
}

static void capture(ModeCtx& m, const Vec3& location, const Quat& rotation, bool attempted, const FloorResult& floor,
                    const MoveRecord& record, float record_dt)
{
    Ctx& ctx = m.ctx;
    FullState& state = ctx.state;
    const BaseInfo prior = state.blackboard.base;
    state.blackboard.floor = floor;
    state.blackboard.has_floor = 1u;

    Vec3 velocity = record_dt > 0.0f ? record.relevant / record_dt : Vec3();
    BaseInfo base;
    if (base_from_floor(ctx, floor, location, base)) {
        // Standing still: keep the contact, so rounding cannot walk the character
        // across its base.
        if (!attempted && prior.body == base.body) {
            base.contact_local = prior.contact_local;
            base.world_offset = prior.world_offset;
        }
        state.blackboard.base = base;
        state.sync.base_body = base.body;
        state.sync.base_bone = base.bone;
        state.sync.base_rotation = base.rotation;
        state.sync.base_position = base.position;
    } else {
        velocity += current_base_velocity(ctx, location);  // leaving a base keeps its velocity
        clear_base(state);
    }
    state.sync.position = location;
    state.sync.orientation = rotation;
    state.sync.velocity = velocity;
}

void simulate_walking(ModeCtx& m, const ProposedMove& move, ModeResult& out)
{
    Ctx& ctx = m.ctx;
    const ages_move_common_settings& common = m.common;
    const FloorParams params = floor_params(common);
    const Shape shape = m.shape;
    const Vec3 up = ctx.up;
    const float cos_limit = common.max_walk_slope_cos;

    const Vec3 start = ctx.state.sync.position;
    const Quat start_rotation = ctx.state.sync.orientation;
    FloorResult floor = starting_floor(m, params);
    ctx.state.sync.move_direction_intent = move.direction_intent;
    ctx.state.sync.angular_velocity = move.angular_velocity;
    const Quat target_rotation = target_orientation(m, move.angular_velocity);
    const Vec3 delta = move.linear_velocity * m.dt;

    MoveRecord record;
    Vec3 location = start;
    Quat rotation = start_rotation;
    bool attempted = false;
    float applied = 0.0f;
    Hit hit;
    init_hit(hit, start, start);

    if (!delta.is_nearly_zero(ctx.cm(kKindaSmallNumber)) || rotations_differ(start_rotation, target_rotation)) {
        attempted = true;
        test_depenetrating_move(ctx, shape, start, start + delta, start_rotation, hit, record);
        applied = hit.time;
        location = location_at(hit, hit.time);
        rotation = slerp(start_rotation, target_rotation, hit.time);

        if (!hit.start_penetrating() && hit.valid_blocking()) {
            if (hit.time > 0.0f && hit.normal.dot(up) > kKindaSmallNumber && is_walkable(ctx, hit, cos_limit)) {
                // A walkable ramp: carry on up it.
                const float left = 1.0f - applied;
                const Vec3 ramp = deflect_onto_ramp(ctx, delta * left, hit, cos_limit, floor.line_trace != 0u);
                test_depenetrating_move(ctx, shape, location, location + ramp, rotation, hit, record);
                location = location_at(hit, hit.time);
                rotation = slerp(rotation, target_rotation, hit.time);
                applied = clamp(applied + hit.time * left, 0.0f, 1.0f);
            }
            if (hit.valid_blocking()) {
                float stepped = 0.0f;
                if ((hit.flags & AGES_MOVE_HIT_NO_STEP_UP) == 0u) {
                    FloorResult step_floor;
                    Vec3 after_step;
                    const Hit move_hit = hit;
                    stepped = step_over(ctx, shape, params, common.max_step_height, delta * (1.0f - applied), location, rotation,
                                        move_hit, floor, step_floor, after_step, record);
                    applied = clamp(applied + stepped * (1.0f - applied), 0.0f, 1.0f);
                    if (stepped > 0.0f) {
                        location = after_step;
                        rotation = target_rotation;
                        applied = 1.0f;
                    }
                }
                if (!(stepped > 0.0f)) {
                    emit_impact(ctx, hit, delta);
                    const float available = 1.0f - applied;
                    const float slid = test_grounded_slide(ctx, shape, delta, location, target_rotation, hit, cos_limit,
                                                           common.max_step_height, record);
                    if (slid > 0.0f) location = location_at(hit, hit.time);
                    rotation = slerp(rotation, target_rotation, slid);
                    applied = clamp(applied + available * slid, 0.0f, 1.0f);
                }
            }
        }

        find_floor(ctx, params, shape, location, floor);
        if (floor.walkable != 0u) {
            location = adjust_to_floor(ctx, shape, location, rotation, cos_limit, false, floor, record);
        } else if (!hit.start_penetrating()) {
            // No floor: the air mode takes the rest of the step.
            out.next_mode = common.air_mode;
            out.remaining_ms = m.step_ms - m.step_ms * applied;
            capture(m, location, rotation, attempted, floor, record, (m.step_ms - out.remaining_ms) * 0.001f);
            return;
        }
    } else {
        // Standing still: look at the floor when the settings ask for it.
        const int32_t policy = settings_of<ages_move_walking_settings>(m.mode).floor_check_policy;
        if (policy == AGES_MOVE_FLOOR_CHECK_ALWAYS ||
            (policy == AGES_MOVE_FLOOR_CHECK_ON_DYNAMIC_BASE && ctx.state.sync.base_body != 0u)) {
            find_floor(ctx, params, shape, location, floor);
            if (floor.hit.start_penetrating()) {
                // Pop out of the floor rather than falling through it.
                const float push = max(floor.hit.penetration_depth, ctx.cm(0.125f)) + ctx.cm(0.125f);
                Hit out_hit;
                test_move(ctx, shape, location, location + ctx.constrain_direction(floor.hit.normal * push), rotation, false, 0u,
                          out_hit);
                location = location_at(out_hit, out_hit.time);
            } else if (floor.walkable == 0u) {
                out.next_mode = common.air_mode;
                out.remaining_ms = m.step_ms;
                capture(m, location, rotation, attempted, floor, record, 0.0f);
                return;
            }
        }
    }
    capture(m, location, rotation, attempted, floor, record, m.dt);
}

}  // namespace sim
}  // namespace move
}  // namespace ages
