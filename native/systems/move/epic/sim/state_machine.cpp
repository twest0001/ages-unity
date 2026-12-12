// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Mover/Source/Mover/Private/MovementModeStateMachine.cpp,
//   Private/DefaultMovementSet/CharacterMoverComponent.cpp (jump and crouch handling),
//   Private/DefaultMovementSet/InstantMovementEffects/BasicInstantMovementEffects.cpp,
//   Private/DefaultMovementSet/MovementModifiers/{StanceModifier,InstancedStanceModifier}.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// One tick: queued commands, instant effects, stance, and the substeps of the
// movement mode state machine.
#include "epic/sim/internal.hpp"

namespace ages {
namespace move {
namespace sim {

namespace {

constexpr uint32_t kMaxTimesToRefundSubstep = 10;
constexpr uint32_t kMaxSubsteps = 24;
constexpr float kRefundEqualMs = 1.0e-4f;
constexpr float kMinSubstepMs = 1.0e-2f;

// Commands of this tick, sorted into what they will do.
struct Pending {
    const Command* moves[AGES_MOVE_MAX_COMMANDS_PER_TICK];
    const Command* effects[AGES_MOVE_MAX_COMMANDS_PER_TICK];
    const Command* modifiers[AGES_MOVE_MAX_COMMANDS_PER_TICK];
    uint32_t modifier_cancels[AGES_MOVE_MAX_COMMANDS_PER_TICK];
    const Command* tag_cancels[AGES_MOVE_MAX_COMMANDS_PER_TICK];
    uint32_t move_count = 0, effect_count = 0, modifier_count = 0, modifier_cancel_count = 0, tag_cancel_count = 0;
    bool jump = false;
    bool crouch = false;
};

const ModeView* current_mode(const Ctx& ctx)
{
    const int32_t slot = ctx.args.set->find_mode(ctx.state.sync.mode);
    return slot >= 0 ? &ctx.args.set->modes[slot] : nullptr;
}

bool on_ground_kind(int32_t kind) { return kind == AGES_MOVE_MODE_WALKING || kind == AGES_MOVE_MODE_NAV_WALKING; }

void switch_mode(Ctx& ctx, uint32_t next, bool reenter)
{
    const uint32_t previous = ctx.state.sync.mode;
    const int32_t slot = next != 0u ? ctx.args.set->find_mode(next) : -1;
    if (slot < 0 || (next == previous && !reenter)) return;
    ctx.state.sync.mode = next;
    const int32_t kind = ctx.args.set->modes[slot].kind;
    if (on_ground_kind(kind)) invalidate_floor(ctx.state);
    if (kind == AGES_MOVE_MODE_NAV_WALKING) {
        ctx.state.blackboard.has_nav = 0u;
        ctx.state.blackboard.has_nav_floor = 0u;
        ctx.state.blackboard.nav_timer = 0.0f;
    }
    if (next != previous) ctx.events.emit(AGES_MOVE_EVENT_MODE_CHANGED, previous, next);
}

// ---- stance ----------------------------------------------------------------------

int32_t find_crouch(const FullState& state)
{
    for (uint32_t i = 0; i < state.modifier_count; ++i)
        if (state.modifiers[i].kind == AGES_MOVE_MODIFIER_STANCE && state.modifiers[i].stance == AGES_MOVE_STANCE_CROUCH)
            return int32_t(i);
    return -1;
}

float crouched_half_height(const Ctx& ctx)
{
    return clamp(ctx.args.set->stance->crouch_half_height, ctx.args.capsule.radius, ctx.args.capsule.half_height);
}

// The capsule keeps its feet where they are. The floor and base are found again.
void resize_capsule(Ctx& ctx, float half_height)
{
    const float change = half_height - ctx.state.capsule.half_height;
    ctx.state.capsule.half_height = half_height;
    ctx.state.sync.position = Vec3(ctx.state.sync.position) + ctx.up * change;
    invalidate_floor(ctx.state);
    clear_base(ctx.state);
}

bool can_stand(Ctx& ctx, bool on_ground)
{
    const float rise = ctx.args.capsule.half_height - ctx.state.capsule.half_height;
    Vec3 position = ctx.state.sync.position;
    if (on_ground) position += ctx.up * (rise + ctx.cm(0.01f));
    const Shape standing = {ctx.state.capsule.radius, ctx.args.capsule.half_height};
    return !overlap_blocked(ctx, position, ctx.state.sync.orientation, standing, 0u);
}

void remove_modifier(Ctx& ctx, uint32_t index)
{
    FullState& state = ctx.state;
    const ModifierSlot slot = state.modifiers[index];
    for (uint32_t i = index + 1; i < state.modifier_count; ++i) state.modifiers[i - 1] = state.modifiers[i];
    memset(&state.modifiers[--state.modifier_count], 0, sizeof(ModifierSlot));
    ctx.events.emit(AGES_MOVE_EVENT_MODIFIER_ENDED, slot.id, slot.kind);
    if (slot.stance == AGES_MOVE_STANCE_CROUCH && find_crouch(state) < 0) {
        resize_capsule(ctx, ctx.args.capsule.half_height);
        ctx.events.emit(AGES_MOVE_EVENT_STANCE_CHANGED, AGES_MOVE_STANCE_NONE, AGES_MOVE_STANCE_CROUCH);
    }
}

void add_crouch(Ctx& ctx, uint32_t id, uint32_t tag)
{
    FullState& state = ctx.state;
    if (find_crouch(state) >= 0 || state.modifier_count >= AGES_MOVE_MAX_MODIFIERS) return;
    ModifierSlot& slot = state.modifiers[state.modifier_count++];
    slot.id = id;
    slot.kind = AGES_MOVE_MODIFIER_STANCE;
    slot.tag = tag;
    slot.stance = AGES_MOVE_STANCE_CROUCH;
    resize_capsule(ctx, crouched_half_height(ctx));
    ctx.events.emit(AGES_MOVE_EVENT_STANCE_CHANGED, AGES_MOVE_STANCE_CROUCH, AGES_MOVE_STANCE_NONE);
}

// ---- instant effects ---------------------------------------------------------------

void jump_effect(Ctx& ctx, const ages_move_common_settings& common, float upwards_speed)
{
    const Vec3 base_velocity = current_base_velocity(ctx, ctx.state.sync.position);
    ctx.state.sync.velocity =
        plane_project(Vec3(ctx.state.sync.velocity), ctx.up) + ctx.up * upwards_speed + base_velocity;
    ctx.state.sync.angular_velocity = ages_vec3{0.0f, 0.0f, 0.0f};
    switch_mode(ctx, common.air_mode, false);
}

// Whether the capsule fits at `position`; the margin lets it rest on surfaces.
bool fits(Ctx& ctx, const Vec3& position, const Quat& rotation)
{
    const float margin = ctx.cm(kSweepEdgeRejectCm);
    const Shape shape = {ctx.state.capsule.radius - margin, ctx.state.capsule.half_height - margin};
    return !overlap_blocked(ctx, position, rotation, shape, 0u);
}

// A free spot at or next to `target`: out of the surfaces it overlaps.
bool find_teleport_spot(Ctx& ctx, const Vec3& target, const Quat& rotation, Vec3& out)
{
    if (fits(ctx, target, rotation)) {
        out = target;
        return true;
    }
    ages_move_query q;
    memset(&q, 0, sizeof(q));
    q.kind = AGES_MOVE_QUERY_SWEEP_CAPSULE;
    q.start = target;
    q.end = target;
    q.rotation = rotation;
    q.radius = ctx.state.capsule.radius;
    q.half_height = ctx.state.capsule.half_height;
    const ages_move_query_result result = ctx.queries.query(q);
    Vec3 push;
    for (uint32_t i = 0; i < result.hit_count && i < AGES_MOVE_MAX_HITS; ++i) {
        const ages_move_hit& hit = result.hits[i];
        if ((hit.flags & AGES_MOVE_HIT_START_PENETRATING) != 0u)
            push += Vec3(hit.normal) * (hit.penetration_depth + ctx.cm(0.125f));
    }
    if (push.is_zero()) return false;
    const Vec3 tries[3] = {ctx.space.vertical(push), ctx.space.horizontal(push), push};
    for (const Vec3& offset : tries) {
        if (offset.is_nearly_zero(ctx.cm(kSmallMoveCm))) continue;
        const Vec3 candidate = ctx.constrain_location(target + offset);
        if (fits(ctx, candidate, rotation)) {
            out = candidate;
            return true;
        }
    }
    return false;
}

void teleport_effect(Ctx& ctx, const ages_move_teleport_params& p)
{
    const Vec3 from = ctx.state.sync.position;
    const Vec3 requested = ctx.constrain_location(p.target_location);
    const Quat rotation = p.use_actor_rotation != 0u ? Quat(ctx.state.sync.orientation) : Quat(p.target_rotation).normalized();
    Vec3 spot;
    if (!find_teleport_spot(ctx, requested, rotation, spot)) {
        ctx.events.emit(AGES_MOVE_EVENT_TELEPORT_FAILED, 0, 0, from, requested);
        return;
    }
    ctx.state.sync.position = spot;
    ctx.state.sync.orientation = rotation;
    invalidate_floor(ctx.state);
    clear_base(ctx.state);
    ctx.state.blackboard.has_nav = 0u;
    ctx.events.emit(AGES_MOVE_EVENT_TELEPORT_SUCCEEDED, 0, 0, from, spot);
}

// Applies one effect; true when it changed the mode.
bool apply_effect(Ctx& ctx, const ages_move_common_settings& common, const Command& command)
{
    const uint32_t before = ctx.state.sync.mode;
    switch (command.kind) {
    case AGES_MOVE_EFFECT_TELEPORT:
        teleport_effect(ctx, command.read<ages_move_teleport_params>());
        break;
    case AGES_MOVE_EFFECT_JUMP_IMPULSE:
        jump_effect(ctx, common, command.read<ages_move_jump_effect_params>().upwards_speed);
        break;
    case AGES_MOVE_EFFECT_APPLY_VELOCITY: {
        const ages_move_apply_velocity_params p = command.read<ages_move_apply_velocity_params>();
        Vec3 velocity = p.velocity;
        if (p.additive != 0u) velocity += Vec3(ctx.state.sync.velocity);
        ctx.state.sync.velocity = velocity;
        ctx.state.sync.angular_velocity = ages_vec3{0.0f, 0.0f, 0.0f};
        switch_mode(ctx, p.force_mode, false);
        break;
    }
    default:
        break;
    }
    return ctx.state.sync.mode != before;
}

// ---- commands --------------------------------------------------------------------

template <class Keep>
uint32_t filter(const Command** list, uint32_t count, Keep keep)
{
    uint32_t out = 0;
    for (uint32_t i = 0; i < count; ++i)
        if (keep(*list[i])) list[out++] = list[i];
    return out;
}

void read_commands(Ctx& ctx, Pending& pending, uint32_t& queued_mode, bool& queued_reenter)
{
    const SimTickArgs& args = ctx.args;
    for (uint32_t i = 0; i < args.command_count && i < AGES_MOVE_MAX_COMMANDS_PER_TICK; ++i) {
        const Command& c = args.commands[i];
        switch (c.type) {
        case AGES_MOVE_CMD_LAYERED_MOVE:
            pending.moves[pending.move_count++] = &c;
            break;
        case AGES_MOVE_CMD_INSTANT_EFFECT:
            pending.effects[pending.effect_count++] = &c;
            break;
        case AGES_MOVE_CMD_MODIFIER_ADD:
            pending.modifiers[pending.modifier_count++] = &c;
            break;
        case AGES_MOVE_CMD_MODIFIER_CANCEL:
            pending.modifier_count = filter(pending.modifiers, pending.modifier_count,
                                            [&](const Command& m) { return m.id != c.target; });
            pending.modifier_cancels[pending.modifier_cancel_count++] = c.target;
            break;
        case AGES_MOVE_CMD_CANCEL_TAG: {
            const bool exact = (c.flags & AGES_MOVE_CMDF_EXACT_TAG) != 0u;
            const auto keep = [&](const Command& m) { return m.tag == 0u || !args.tag_matches(m.tag, c.tag, exact); };
            pending.move_count = filter(pending.moves, pending.move_count, keep);
            pending.modifier_count = filter(pending.modifiers, pending.modifier_count, keep);
            pending.tag_cancels[pending.tag_cancel_count++] = &c;
            break;
        }
        case AGES_MOVE_CMD_SET_MODE:
            if ((c.flags & AGES_MOVE_CMDF_IMMEDIATE) != 0u) {
                switch_mode(ctx, c.mode, (c.flags & AGES_MOVE_CMDF_REENTER) != 0u);
            } else {
                queued_mode = c.mode;
                queued_reenter = (c.flags & AGES_MOVE_CMDF_REENTER) != 0u;
            }
            break;
        default:
            break;
        }
    }
}

void apply_cancellations(Ctx& ctx, const Pending& pending, Residual& residual)
{
    for (uint32_t t = 0; t < pending.tag_cancel_count; ++t) {
        const Command& c = *pending.tag_cancels[t];
        const bool exact = (c.flags & AGES_MOVE_CMDF_EXACT_TAG) != 0u;
        cancel_moves_by_tag(ctx, c.tag, exact, residual);
        for (uint32_t i = 0; i < ctx.state.modifier_count;) {
            if (ctx.state.modifiers[i].tag != 0u && ctx.args.tag_matches(ctx.state.modifiers[i].tag, c.tag, exact))
                remove_modifier(ctx, i);
            else
                ++i;
        }
    }
}

void apply_modifiers(Ctx& ctx, const Pending& pending)
{
    for (uint32_t c = 0; c < pending.modifier_cancel_count; ++c) {
        for (uint32_t i = 0; i < ctx.state.modifier_count;) {
            if (ctx.state.modifiers[i].id == pending.modifier_cancels[c])
                remove_modifier(ctx, i);
            else
                ++i;
        }
    }
    for (uint32_t i = 0; i < pending.modifier_count; ++i) {
        const Command& m = *pending.modifiers[i];
        if (m.kind == AGES_MOVE_MODIFIER_STANCE &&
            m.read<ages_move_stance_params>().stance == AGES_MOVE_STANCE_CROUCH)
            add_crouch(ctx, m.id, m.tag);
    }
    if (pending.crouch) add_crouch(ctx, kSimIdBit | ++ctx.state.next_sim_id, 0u);
}

ages_move_common_settings effective_common(const Ctx& ctx)
{
    ages_move_common_settings common = *ctx.args.set->common;
    if (find_crouch(ctx.state) >= 0) {
        common.max_speed = ctx.args.set->stance->crouching_max_speed;
        common.acceleration = ctx.args.set->stance->crouching_max_acceleration;
    }
    return common;
}

// Jump and crouch from this tick's input.
void handle_input(Ctx& ctx, Pending& pending)
{
    const uint32_t flags = ctx.args.input->flags;
    const ModeView* mode = current_mode(ctx);
    const bool on_ground = mode && on_ground_kind(mode->kind);
    if ((ctx.args.flags & AGES_MOVE_CHAR_HANDLE_JUMP) != 0u && (flags & AGES_MOVE_INPUT_JUMP_JUST_PRESSED) != 0u &&
        on_ground) {
        pending.jump = true;
        ctx.events.emit(AGES_MOVE_EVENT_JUMPED);
    }
    if ((ctx.args.flags & AGES_MOVE_CHAR_HANDLE_STANCE) == 0u) return;
    const bool wants = (flags & AGES_MOVE_INPUT_WANTS_CROUCH) != 0u;
    const int32_t crouch = find_crouch(ctx.state);
    if (crouch >= 0 && !wants) {
        if (can_stand(ctx, on_ground)) remove_modifier(ctx, uint32_t(crouch));
    } else if (crouch < 0 && wants) {
        pending.crouch = true;
    }
}

void run_mode(ModeCtx& m, const LayeredResult& layered, const Residual& residual, ModeResult& result)
{
    ProposedMove move;
    switch (m.mode.kind) {
    case AGES_MOVE_MODE_WALKING: generate_walking(m, move); break;
    case AGES_MOVE_MODE_FALLING: generate_falling(m, move); break;
    case AGES_MOVE_MODE_FLYING: generate_flying(m, move); break;
    case AGES_MOVE_MODE_NAV_WALKING: generate_nav_walking(m, move); break;
    default: return;
    }
    LayeredResult add = layered;
    // Falling keeps gravity under root motion that would override everything.
    if (add.root_motion_override && add.move.mix_mode == AGES_MOVE_MIX_OVERRIDE_ALL && m.mode.kind == AGES_MOVE_MODE_FALLING)
        add.move.mix_mode = AGES_MOVE_MIX_OVERRIDE_ALL_BUT_VERTICAL;
    mix_proposed_moves(m.ctx, add, move);
    apply_residual(residual, move);
    move.linear_velocity = m.ctx.constrain_direction(move.linear_velocity);

    switch (m.mode.kind) {
    case AGES_MOVE_MODE_WALKING: simulate_walking(m, move, result); break;
    case AGES_MOVE_MODE_FALLING: simulate_falling(m, move, result); break;
    case AGES_MOVE_MODE_FLYING: simulate_flying(m, move, result); break;
    default: simulate_nav_walking(m, move, result); break;
    }
}

}  // namespace

void tick(const SimTickArgs& args, FullState& state, QueryHook& queries, EventSink& events)
{
    Ctx ctx{args, state, queries, events, *args.space, args.space->up()};
    state.sync.position = ctx.constrain_location(state.sync.position);
    if (args.set->find_mode(state.sync.mode) < 0) state.sync.mode = args.set->default_mode;
    // The standing capsule may have changed since the last tick.
    state.capsule = args.capsule;
    if (find_crouch(state) >= 0) state.capsule.half_height = crouched_half_height(ctx);

    {
        const ages_move_common_settings common = effective_common(ctx);
        update_based_movement(ctx, {state.capsule.radius, state.capsule.half_height}, common);
    }

    Pending pending;
    uint32_t queued_mode = 0;
    bool queued_reenter = false;
    handle_input(ctx, pending);
    read_commands(ctx, pending, queued_mode, queued_reenter);
    switch_mode(ctx, queued_mode, queued_reenter);

    const Quat tick_orientation = state.sync.orientation;
    float used = 0.0f;
    uint32_t refunds = 0;
    bool remove_finished = true;
    for (uint32_t substep = 0; substep < kMaxSubsteps && args.step_ms - used > kMinSubstepMs; ++substep) {
        const bool first = substep == 0;
        const float step_ms = args.step_ms - used;
        const float dt = step_ms * 0.001f;
        const double now_ms = args.base_time_ms + double(used);

        Residual residual;
        if (first) apply_cancellations(ctx, pending, residual);
        ages_move_common_settings common = effective_common(ctx);
        MoveCtx moves{ctx, common, {state.capsule.radius, state.capsule.half_height}, now_ms, step_ms, dt, tick_orientation};
        // Finished moves go before new ones start, so a move of no duration runs
        // once. A substep that used no time keeps the moves it started.
        remove_finished_moves(moves, !remove_finished, residual);
        if (first) {
            for (uint32_t i = 0; i < pending.move_count; ++i) activate_move(moves, *pending.moves[i]);
            apply_modifiers(ctx, pending);
        }
        // Stance may have changed the capsule and the speeds.
        common = effective_common(ctx);
        moves.shape = {state.capsule.radius, state.capsule.half_height};

        bool mode_set_by_effect = false;
        if (first) {
            if (pending.jump) mode_set_by_effect = (jump_effect(ctx, common, common.jump_upwards_speed), true);
            for (uint32_t i = 0; i < pending.effect_count; ++i)
                mode_set_by_effect = apply_effect(ctx, common, *pending.effects[i]) || mode_set_by_effect;
        }

        LayeredResult layered;
        generate_layered_moves(moves, remove_finished, layered);
        if (layered.has_contributions && layered.move.preferred_mode != 0u && !mode_set_by_effect)
            switch_mode(ctx, layered.move.preferred_mode, false);

        const ModeView* mode = current_mode(ctx);
        if (!mode) break;
        ModeCtx m{ctx, *mode, common, moves.shape, step_ms, dt};
        ModeResult result;
        run_mode(m, layered, residual, result);
        if (ctx.planar()) {
            state.sync.position = ctx.constrain_location(state.sync.position);
            state.sync.velocity = ctx.constrain_direction(state.sync.velocity);
        }

        const float remaining = clamp(result.remaining_ms, 0.0f, step_ms);
        // A substep that used no time is given back a limited number of times.
        if (abs(remaining - step_ms) <= kRefundEqualMs) {
            if (++refunds >= kMaxTimesToRefundSubstep) used += step_ms;
        } else {
            refunds = 0;
        }
        const float used_now = step_ms - remaining;
        used += used_now;
        switch_mode(ctx, result.next_mode, false);
        remove_finished = used_now > 0.0f;
    }

    const ModeView* mode = current_mode(ctx);
    uint32_t flags = 0;
    if (mode) flags |= on_ground_kind(mode->kind) ? AGES_MOVE_SYNC_ON_GROUND : AGES_MOVE_SYNC_IN_AIR;
    if (find_crouch(state) >= 0) flags |= AGES_MOVE_SYNC_CROUCHED;
    state.sync.flags = flags;
}

}  // namespace sim
}  // namespace move
}  // namespace ages
