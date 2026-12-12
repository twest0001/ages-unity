// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Mover/Source/Mover/Private/{LayeredMove,LayeredMoveGroup}.cpp,
//   Private/DefaultMovementSet/LayeredMoves/{BasicLayeredMoves,LaunchMove,MultiJumpLayeredMove}.cpp,
//   Private/DefaultMovementSet/MovementModifiers/JumpToModifier.cpp (jump-to timing),
//   Private/MoveLibrary/MovementMixer.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Layered moves: their lifetime, each kind's velocity, and mixing.
#include "epic/sim/internal.hpp"

namespace ages {
namespace move {
namespace sim {

// A slot keeps a params struct without its size and version words.
constexpr uint32_t kParamsHeader = 8;
// Float seconds turned into milliseconds are not exact.
constexpr double kTimeSlackMs = 1.0e-3;

uint32_t move_kind_params_size(uint32_t kind)
{
    switch (kind) {
    case AGES_MOVE_LAYERED_LINEAR_VELOCITY: return sizeof(ages_move_linear_velocity_params);
    case AGES_MOVE_LAYERED_JUMP_IMPULSE: return sizeof(ages_move_jump_impulse_params);
    case AGES_MOVE_LAYERED_JUMP_TO: return sizeof(ages_move_jump_to_params);
    case AGES_MOVE_LAYERED_MOVE_TO: return sizeof(ages_move_move_to_params);
    case AGES_MOVE_LAYERED_RADIAL_IMPULSE: return sizeof(ages_move_radial_impulse_params);
    case AGES_MOVE_LAYERED_LAUNCH: return sizeof(ages_move_launch_params);
    case AGES_MOVE_LAYERED_MULTI_JUMP: return sizeof(ages_move_multi_jump_params);
    case AGES_MOVE_LAYERED_ROOT_MOTION: return sizeof(ages_move_root_motion_params);
    default: return 0;
    }
}

template <class P>
static P slot_params(const MoveSlot& slot)
{
    static_assert(sizeof(P) - kParamsHeader <= kMoveParamBytes, "move params too large");
    P out;
    memset(&out, 0, sizeof(out));
    memcpy(reinterpret_cast<uint8_t*>(&out) + kParamsHeader, slot.params, sizeof(P) - kParamsHeader);
    return out;
}

template <class P>
static void store_params(MoveSlot& slot, const P& params)
{
    memcpy(slot.params, reinterpret_cast<const uint8_t*>(&params) + kParamsHeader, sizeof(P) - kParamsHeader);
}

static ages_move_layered_common common_of(const MoveSlot& slot)
{
    ages_move_layered_common out;
    memcpy(&out, slot.params, sizeof(out));
    return out;
}

static double duration_ms(const ages_move_layered_common& c) { return double(c.duration) * 1000.0; }

static bool finished(const MoveSlot& slot, double now_ms)
{
    if (slot.forced_end != 0u) return true;
    const double d = duration_ms(common_of(slot));
    return d == 0.0 || (d > 0.0 && slot.start_ms + d <= now_ms + kTimeSlackMs);
}

bool activate_move(const MoveCtx& m, const Command& command)
{
    FullState& state = m.ctx.state;
    const uint32_t size = move_kind_params_size(uint32_t(command.kind));
    if (size == 0u || state.move_count >= AGES_MOVE_MAX_LAYERED_MOVES) return false;
    MoveSlot& slot = state.moves[state.move_count++];
    memset(&slot, 0, sizeof(slot));
    slot.start_ms = m.now_ms;
    slot.last_jump_ms = 0.0;
    slot.id = command.id;
    slot.kind = uint32_t(command.kind);
    slot.tag = command.tag;
    const uint32_t have = command.param_size < size ? command.param_size : size;
    if (have > kParamsHeader) memcpy(slot.params, command.params + kParamsHeader, have - kParamsHeader);
    return true;
}

static void gather_residual(const ages_move_layered_common& c, Residual& r)
{
    const bool overrides =
        c.mix_mode == AGES_MOVE_MIX_OVERRIDE_VELOCITY || c.mix_mode == AGES_MOVE_MIX_OVERRIDE_ALL;
    if (c.finish_velocity_mode == AGES_MOVE_FINISH_SET_VELOCITY) {
        r.apply = true;
        if (c.mix_mode == AGES_MOVE_MIX_ADDITIVE_VELOCITY) {
            if (!r.overridden) r.velocity += c.finish_set_velocity;
        } else if (overrides) {
            r.overridden = true;
            r.velocity = c.finish_set_velocity;
        }
    } else if (c.finish_velocity_mode == AGES_MOVE_FINISH_CLAMP_VELOCITY) {
        if (c.mix_mode == AGES_MOVE_MIX_ADDITIVE_VELOCITY) {
            if (!r.clamp_overridden && (r.clamping < 0.0f || r.clamping > c.finish_clamp_velocity))
                r.clamping = c.finish_clamp_velocity;
        } else if (overrides) {
            r.clamp_overridden = true;
            r.clamping = c.finish_clamp_velocity;
        }
    }
}

static void remove_slot(Ctx& ctx, uint32_t index, Residual& residual)
{
    FullState& state = ctx.state;
    const MoveSlot& slot = state.moves[index];
    gather_residual(common_of(slot), residual);
    ctx.events.emit(AGES_MOVE_EVENT_LAYERED_MOVE_ENDED, slot.id, slot.kind);
    for (uint32_t i = index + 1; i < state.move_count; ++i) state.moves[i - 1] = state.moves[i];
    memset(&state.moves[--state.move_count], 0, sizeof(MoveSlot));
}

void cancel_moves_by_tag(Ctx& ctx, uint32_t tag, bool exact, Residual& residual)
{
    for (uint32_t i = 0; i < ctx.state.move_count;) {
        const MoveSlot& slot = ctx.state.moves[i];
        if (slot.tag != 0u && ctx.args.tag_matches(slot.tag, tag, exact))
            remove_slot(ctx, i, residual);
        else
            ++i;
    }
}

void remove_finished_moves(const MoveCtx& m, bool keep_started_now, Residual& residual)
{
    for (uint32_t i = 0; i < m.ctx.state.move_count;) {
        const MoveSlot& slot = m.ctx.state.moves[i];
        if ((!keep_started_now || slot.start_ms < m.now_ms) && finished(slot, m.now_ms))
            remove_slot(m.ctx, i, residual);
        else
            ++i;
    }
}

// ---- each kind -----------------------------------------------------------------

static float curve_value(const SetView& set, uint32_t id, float t, float missing)
{
    const CurveView* curve = id ? set.find_curve(id) : nullptr;
    return curve ? curve->eval(t).x : missing;  // AGES-AXIS-OK: a float curve's one component
}

// A float curve read at `fraction` of its own time range.
static float curve_at_fraction(const SetView& set, uint32_t id, float fraction)
{
    const CurveView* curve = id ? set.find_curve(id) : nullptr;
    return curve ? curve->eval(lerp(curve->t0, curve->t1, fraction)).x : fraction;  // AGES-AXIS-OK: a float curve's one component
}

// A vector curve at `fraction` of its time range, given in the reference frame
// (the host axes of a character facing forward, upright).
static Vec3 vector_at_fraction(const SetView& set, uint32_t id, float fraction)
{
    const CurveView* curve = id ? set.find_curve(id) : nullptr;
    return curve ? curve->eval(lerp(curve->t0, curve->t1, fraction)) : Vec3();
}

static float elapsed_fraction(const MoveCtx& m, const MoveSlot& slot, double duration)
{
    return duration > 0.0 ? float((m.now_ms - slot.start_ms) / duration) : 0.0f;
}

static Vec3 base_velocity_here(const MoveCtx& m)
{
    return current_base_velocity(m.ctx, m.ctx.state.sync.position);
}

static bool generate_linear_velocity(const MoveCtx& m, MoveSlot& slot, ProposedMove& out)
{
    ages_move_linear_velocity_params p = slot_params<ages_move_linear_velocity_params>(slot);
    const Quat orientation = m.ctx.state.sync.orientation;
    Vec3 velocity = p.velocity;
    if ((p.flags & AGES_MOVE_VELOCITY_START_RELATIVE) != 0u && slot.start_ms == m.now_ms) {
        // Relative once: fixed in the world from here on.
        velocity = orientation.rotate(velocity);
        p.velocity = velocity;
        p.flags &= ~AGES_MOVE_VELOCITY_START_RELATIVE;
        store_params(slot, p);
    }
    if ((p.flags & AGES_MOVE_VELOCITY_ALWAYS_RELATIVE) != 0u) velocity = orientation.rotate(velocity);
    if (p.magnitude_curve != 0u) {
        const double d = duration_ms(p.common);
        const float t = d > 0.0 ? clamp(elapsed_fraction(m, slot, d), 0.0f, 1.0f) : float(m.now_ms);
        velocity *= curve_value(*m.ctx.args.set, p.magnitude_curve, t, 1.0f);
    }
    out.linear_velocity = velocity;
    return true;
}

static bool generate_jump_impulse(const MoveCtx& m, MoveSlot& slot, ProposedMove& out)
{
    const ages_move_jump_impulse_params p = slot_params<ages_move_jump_impulse_params>(slot);
    if (p.common.mix_mode != AGES_MOVE_MIX_OVERRIDE_VELOCITY) return false;
    out.linear_velocity =
        plane_project(Vec3(m.ctx.state.sync.velocity), m.ctx.up) + m.ctx.up * p.upwards_speed + base_velocity_here(m);
    return true;
}

static bool generate_jump_to(const MoveCtx& m, MoveSlot& slot, ProposedMove& out)
{
    const ages_move_jump_to_params p = slot_params<ages_move_jump_to_params>(slot);
    const SetView& set = *m.ctx.args.set;
    const double d = duration_ms(p.common);
    if (!(d > 0.0)) return false;
    const float current = clamp(elapsed_fraction(m, slot, d), 0.0f, 1.0f);
    const float target = clamp(current + float(double(m.step_ms) / d), 0.0f, 1.0f);
    const Space& space = m.ctx.space;
    const Quat facing = space.upright(p.use_actor_rotation != 0u ? Quat(m.ctx.state.sync.orientation) : Quat(p.jump_rotation));

    const auto relative = [&](float fraction) {
        Vec3 offset;
        if (p.path_offset_curve != 0u) {
            offset = vector_at_fraction(set, p.path_offset_curve, fraction);
        } else {
            const float phi = 2.0f * fraction - 1.0f;
            offset = space.host_up * ((1.0f - phi * phi) * (p.jump_height >= 0.0f ? 1.0f : m.ctx.cm(1.0f)));
        }
        if (p.jump_height >= 0.0f) offset += space.host_up * (offset.dot(space.host_up) * (p.jump_height - 1.0f));
        return facing.rotate(space.forward * (fraction * p.jump_distance) + offset);
    };
    const float from = curve_at_fraction(set, p.time_mapping_curve, current);
    const float to = curve_at_fraction(set, p.time_mapping_curve, target);
    out.linear_velocity = (relative(to) - relative(from)) / m.dt;
    out.preferred_mode = m.common.air_mode;
    return true;
}

static bool generate_move_to(const MoveCtx& m, MoveSlot& slot, ProposedMove& out)
{
    const ages_move_move_to_params p = slot_params<ages_move_move_to_params>(slot);
    const SetView& set = *m.ctx.args.set;
    const double d = duration_ms(p.common);
    if (!(d > 0.0)) return false;

    Vec3 target = p.target_location;
    if (p.target_body != 0u) {
        const ages_move_body_pose* pose = m.ctx.args.find_body(p.target_body);
        if (!pose) return false;
        target = Vec3(pose->position) + Quat(pose->rotation).rotate(target);
    }
    const Vec3 start = p.start_location;
    const Quat toward = m.ctx.space.upright(m.ctx.space.make_frame(target - start, m.ctx.up));
    const auto point = [&](float fraction) {
        return start + (target - start) * fraction + toward.rotate(vector_at_fraction(set, p.path_offset_curve, fraction));
    };

    const float elapsed = elapsed_fraction(m, slot, d);
    const float fraction = curve_at_fraction(set, p.time_mapping_curve, elapsed);
    const Vec3 wanted = point(fraction);
    Vec3 velocity = (wanted - Vec3(m.ctx.state.sync.position)) / m.dt;
    if (p.restrict_speed_to_expected != 0u && !velocity.is_nearly_zero()) {
        const float previous = float((m.now_ms - slot.start_ms - double(m.step_ms)) / d);
        const float expected = ((wanted - point(previous)) / m.dt).size();
        if (velocity.size_squared() > square(expected + m.ctx.cm(0.5f))) velocity = velocity.safe_normal() * expected;
    }
    out.linear_velocity = velocity;
    return true;
}

static bool generate_radial_impulse(const MoveCtx& m, MoveSlot& slot, ProposedMove& out)
{
    const ages_move_radial_impulse_params p = slot_params<ages_move_radial_impulse_params>(slot);
    const SetView& set = *m.ctx.args.set;
    Vec3 centre = p.location;
    if (p.location_body != 0u) {
        const ages_move_body_pose* pose = m.ctx.args.find_body(p.location_body);
        if (!pose) return false;
        centre = Vec3(pose->position) + Quat(pose->rotation).rotate(centre);
    }
    const Vec3 position = m.ctx.state.sync.position;
    const float distance = (centre - position).size();
    if (!(distance < p.radius)) return false;

    float factor = 1.0f;
    if (p.distance_falloff_curve != 0u)
        factor -= 1.0f - curve_value(set, p.distance_falloff_curve, clamp(distance / p.radius, 0.0f, 1.0f), 1.0f);
    const double d = duration_ms(p.common);
    if (p.magnitude_curve != 0u && d > 0.0)
        factor -= 1.0f - curve_value(set, p.magnitude_curve, clamp(elapsed_fraction(m, slot, d), 0.0f, 1.0f), 1.0f);
    const float magnitude = p.magnitude * clamp(factor, 0.0f, 1.0f);

    Vec3 velocity;
    if (p.use_fixed_world_direction != 0u) {
        velocity = Vec3(p.fixed_world_direction) * magnitude;
    } else {
        velocity = (centre - position).safe_normal() * magnitude;
        if (p.is_push != 0u) velocity = -velocity;
    }
    if (p.no_vertical_velocity != 0u) velocity = plane_project(velocity, m.ctx.up);
    out.linear_velocity = velocity;
    return true;
}

static bool generate_launch(const MoveCtx& m, MoveSlot& slot, ProposedMove& out)
{
    (void)m;
    const ages_move_launch_params p = slot_params<ages_move_launch_params>(slot);
    out.linear_velocity = p.launch_velocity;
    out.preferred_mode = p.force_mode;
    return true;
}

static bool generate_multi_jump(const MoveCtx& m, MoveSlot& slot, ProposedMove& out)
{
    const ages_move_multi_jump_params p = slot_params<ages_move_multi_jump_params>(slot);
    const Blackboard& board = m.ctx.state.blackboard;
    const bool started_now = slot.start_ms == m.now_ms;
    if (started_now) slot.jumps_remaining = p.maximum_in_air_jumps;
    const bool on_floor = board.has_floor != 0u && board.floor.walkable != 0u;
    const bool pressed = (m.ctx.args.input->flags & AGES_MOVE_INPUT_JUMP_JUST_PRESSED) != 0u;

    bool jumped = false;
    if (pressed) {
        if (started_now && on_floor) {
            jumped = true;
        } else if (m.now_ms > slot.last_jump_ms && slot.jumps_remaining > 0) {
            --slot.jumps_remaining;
            jumped = true;
        }
    }
    if (jumped) {
        slot.last_jump_ms = m.now_ms;
        out.preferred_mode = m.common.air_mode;
        if (p.common.mix_mode == AGES_MOVE_MIX_ADDITIVE_VELOCITY)
            out.linear_velocity = m.ctx.up * p.upwards_speed;
        else
            out.linear_velocity = plane_project(Vec3(m.ctx.state.sync.velocity), m.ctx.up) + m.ctx.up * p.upwards_speed +
                                  base_velocity_here(m);
    } else {
        out.mix_mode = AGES_MOVE_MIX_ADDITIVE_VELOCITY;
    }
    if ((on_floor && slot.start_ms < m.now_ms) || slot.jumps_remaining <= 0) slot.forced_end = 1u;
    return jumped;
}

static bool generate_root_motion(const MoveCtx& m, MoveSlot& slot, ProposedMove& out)
{
    const ages_move_input& input = *m.ctx.args.input;
    if ((input.flags & AGES_MOVE_INPUT_HAS_ROOT_MOTION) == 0u) return false;
    const ages_move_root_motion_params p = slot_params<ages_move_root_motion_params>(slot);
    // This tick's root motion, in the character's space as the tick began.
    out.linear_velocity = m.tick_orientation.rotate(input.root_motion_translation) * (p.scale / m.ctx.args.dt);
    const Quat turn = input.root_motion_rotation;
    const float norm = turn.x * turn.x + turn.y * turn.y + turn.z * turn.z + turn.w * turn.w;  // AGES-AXIS-OK: quaternion norm
    if (norm > 0.5f && norm < 2.0f) {
        const Vec3 local = turn.normalized().to_rotation_vector() / m.ctx.args.dt;
        out.angular_velocity = m.tick_orientation.rotate(local);
    }
    return true;
}

static bool generate_move(const MoveCtx& m, MoveSlot& slot, ProposedMove& out)
{
    out = ProposedMove();
    out.mix_mode = common_of(slot).mix_mode;
    switch (slot.kind) {
    case AGES_MOVE_LAYERED_LINEAR_VELOCITY: return generate_linear_velocity(m, slot, out);
    case AGES_MOVE_LAYERED_JUMP_IMPULSE: return generate_jump_impulse(m, slot, out);
    case AGES_MOVE_LAYERED_JUMP_TO: return generate_jump_to(m, slot, out);
    case AGES_MOVE_LAYERED_MOVE_TO: return generate_move_to(m, slot, out);
    case AGES_MOVE_LAYERED_RADIAL_IMPULSE: return generate_radial_impulse(m, slot, out);
    case AGES_MOVE_LAYERED_LAUNCH: return generate_launch(m, slot, out);
    case AGES_MOVE_LAYERED_MULTI_JUMP: return generate_multi_jump(m, slot, out);
    case AGES_MOVE_LAYERED_ROOT_MOTION: return generate_root_motion(m, slot, out);
    default: return false;
    }
}

// ---- mixing ----------------------------------------------------------------------

void generate_layered_moves(const MoveCtx& m, bool first_pass, LayeredResult& out)
{
    out = LayeredResult();
    uint32_t highest = 0;
    double earliest = __builtin_huge_val();
    FullState& state = m.ctx.state;
    for (uint32_t i = 0; i < state.move_count; ++i) {
        MoveSlot& slot = state.moves[i];
        ProposedMove step;
        if (!generate_move(m, slot, step)) continue;
        // A move may ask for a mode only as it starts.
        if (!(first_pass && slot.start_ms >= m.now_ms)) step.preferred_mode = 0;
        step.has_direction_intent = step.has_direction_intent && !step.direction_intent.is_nearly_zero();
        if (slot.kind == AGES_MOVE_LAYERED_ROOT_MOTION && step.mix_mode == AGES_MOVE_MIX_OVERRIDE_ALL)
            out.root_motion_override = true;
        out.has_contributions = true;

        const uint32_t priority = common_of(slot).priority;
        const auto wins = [&]() {
            if (priority > highest) {
                highest = priority;
                earliest = slot.start_ms;
                return true;
            }
            if (priority == highest && slot.start_ms < earliest) {
                earliest = slot.start_ms;
                return true;
            }
            return false;
        };

        ProposedMove& total = out.move;
        if (step.has_direction_intent && total.mix_mode != AGES_MOVE_MIX_OVERRIDE_ALL && priority >= highest) {
            total.direction_intent = step.direction_intent;
            total.has_direction_intent = true;
        }
        switch (step.mix_mode) {
        case AGES_MOVE_MIX_OVERRIDE_VELOCITY:
            if (wins()) {
                if (step.preferred_mode != 0u && total.mix_mode != AGES_MOVE_MIX_OVERRIDE_ALL)
                    total.preferred_mode = step.preferred_mode;
                total.mix_mode = AGES_MOVE_MIX_OVERRIDE_VELOCITY;
                total.linear_velocity = step.linear_velocity;
                total.angular_velocity = step.angular_velocity;
            }
            break;
        case AGES_MOVE_MIX_ADDITIVE_VELOCITY:
            if (total.mix_mode != AGES_MOVE_MIX_OVERRIDE_VELOCITY && total.mix_mode != AGES_MOVE_MIX_OVERRIDE_ALL) {
                if (step.preferred_mode != 0u) total.preferred_mode = step.preferred_mode;
                total.linear_velocity += step.linear_velocity;
                total.angular_velocity += step.angular_velocity;
            }
            break;
        case AGES_MOVE_MIX_OVERRIDE_ALL:
        case AGES_MOVE_MIX_OVERRIDE_ALL_BUT_VERTICAL:
            if (wins()) total = step;
            break;
        default:
            break;
        }
    }
}

void mix_proposed_moves(const Ctx& ctx, const LayeredResult& layered, ProposedMove& mode)
{
    if (!layered.has_contributions) return;
    const ProposedMove& add = layered.move;
    if (add.has_direction_intent && mode.mix_mode != AGES_MOVE_MIX_OVERRIDE_ALL) {
        mode.direction_intent = add.direction_intent;
        mode.has_direction_intent = true;
    }
    switch (add.mix_mode) {
    case AGES_MOVE_MIX_OVERRIDE_ALL:
        mode = add;
        break;
    case AGES_MOVE_MIX_ADDITIVE_VELOCITY:
        mode.linear_velocity += add.linear_velocity;
        mode.angular_velocity += add.angular_velocity;
        break;
    case AGES_MOVE_MIX_OVERRIDE_VELOCITY:
        mode.linear_velocity = add.linear_velocity;
        mode.angular_velocity = add.angular_velocity;
        break;
    case AGES_MOVE_MIX_OVERRIDE_ALL_BUT_VERTICAL: {
        const Vec3 vertical = ctx.space.vertical(mode.linear_velocity);
        mode = add;
        mode.linear_velocity = ctx.space.horizontal(add.linear_velocity) + vertical;
        break;
    }
    default:
        break;
    }
}

void apply_residual(const Residual& residual, ProposedMove& move)
{
    if (residual.apply) move.linear_velocity = residual.velocity;
    if (residual.clamping >= 0.0f) move.linear_velocity = move.linear_velocity.clamped_to_max_size(residual.clamping);
}

bool validate_move_slot(const SetView& set, const MoveSlot& slot)
{
    (void)set;
    if (move_kind_params_size(slot.kind) == 0u) return false;
    const ages_move_layered_common c = common_of(slot);
    return __builtin_isfinite(slot.start_ms) && __builtin_isfinite(slot.last_jump_ms) && is_finite(c.duration) &&
           c.mix_mode >= AGES_MOVE_MIX_ADDITIVE_VELOCITY && c.mix_mode <= AGES_MOVE_MIX_OVERRIDE_ALL_BUT_VERTICAL &&
           c.finish_velocity_mode >= AGES_MOVE_FINISH_MAINTAIN_LAST &&
           c.finish_velocity_mode <= AGES_MOVE_FINISH_CLAMP_VELOCITY && Vec3(c.finish_set_velocity).is_finite() &&
           is_finite(c.finish_clamp_velocity) && slot.forced_end <= 1u;
}

}  // namespace sim
}  // namespace move
}  // namespace ages
