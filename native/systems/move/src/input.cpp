// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Per-tick intake (MAIN): inputs, commands and dynamic body poses, all validated.
#include "src/runtime.hpp"

namespace ages {
namespace move {

namespace {

bool finite3(const ages_vec3& v) { return sim::Vec3(v).is_finite(); }
bool finite(float v) { return sim::is_finite(v); }

bool fix_quat(ages_quat& q)
{
    if (!sim::Quat(q).is_finite()) return false;
    if (q.x == 0.0f && q.y == 0.0f && q.z == 0.0f && q.w == 0.0f) q = ages_quat{0.0f, 0.0f, 0.0f, 1.0f};
    else q = ages::dmath::quat_normalize(q);
    return true;
}

// The first tick that has not started yet (after any re-simulation).
int64_t next_open_tick(const World& w)
{
    if (w.resim_next != AGES_MOVE_NO_TICK) return w.resim_end + 1;
    return w.in_tick ? w.tick + 1 : w.next_tick;
}

uint32_t params_size(int32_t type, int32_t kind)
{
    if (type == AGES_MOVE_CMD_LAYERED_MOVE) {
        switch (kind) {
        case AGES_MOVE_LAYERED_LINEAR_VELOCITY: return sizeof(ages_move_linear_velocity_params);
        case AGES_MOVE_LAYERED_JUMP_IMPULSE: return sizeof(ages_move_jump_impulse_params);
        case AGES_MOVE_LAYERED_JUMP_TO: return sizeof(ages_move_jump_to_params);
        case AGES_MOVE_LAYERED_MOVE_TO: return sizeof(ages_move_move_to_params);
        case AGES_MOVE_LAYERED_RADIAL_IMPULSE: return sizeof(ages_move_radial_impulse_params);
        case AGES_MOVE_LAYERED_LAUNCH: return sizeof(ages_move_launch_params);
        case AGES_MOVE_LAYERED_MULTI_JUMP: return sizeof(ages_move_multi_jump_params);
        case AGES_MOVE_LAYERED_ROOT_MOTION: return sizeof(ages_move_root_motion_params);
        }
    } else if (type == AGES_MOVE_CMD_INSTANT_EFFECT) {
        switch (kind) {
        case AGES_MOVE_EFFECT_TELEPORT: return sizeof(ages_move_teleport_params);
        case AGES_MOVE_EFFECT_JUMP_IMPULSE: return sizeof(ages_move_jump_effect_params);
        case AGES_MOVE_EFFECT_APPLY_VELOCITY: return sizeof(ages_move_apply_velocity_params);
        }
    } else if (type == AGES_MOVE_CMD_MODIFIER_ADD) {
        if (kind == AGES_MOVE_MODIFIER_STANCE) return sizeof(ages_move_stance_params);
    }
    return 0;
}

bool common_valid(const ages_move_layered_common& c)
{
    return finite(c.duration) && c.mix_mode >= AGES_MOVE_MIX_ADDITIVE_VELOCITY
        && c.mix_mode <= AGES_MOVE_MIX_OVERRIDE_ALL_BUT_VERTICAL && c.priority <= 255u
        && c.finish_velocity_mode >= AGES_MOVE_FINISH_MAINTAIN_LAST
        && c.finish_velocity_mode <= AGES_MOVE_FINISH_CLAMP_VELOCITY && finite3(c.finish_set_velocity)
        && finite(c.finish_clamp_velocity);
}

bool curve_ok(const Set& set, uint32_t id, uint32_t components)
{
    if (!id) return true;
    const sim::CurveView* curve = set.view.find_curve(id);
    return curve && curve->components == components;
}

bool mode_ok(const Set& set, uint32_t name_id) { return !name_id || set.view.find_mode(name_id) >= 0; }

}  // namespace

bool input_valid(const ages_move_input& in)
{
    return finite3(in.move_input) && in.move_input_type >= AGES_MOVE_INPUT_NONE
        && in.move_input_type <= AGES_MOVE_INPUT_VELOCITY && finite3(in.orientation_intent)
        && sim::Quat(in.control_rotation).is_finite() && finite3(in.root_motion_translation)
        && sim::Quat(in.root_motion_rotation).is_finite();
}

bool body_pose_valid(const ages_move_body_pose& p)
{
    return p.body != 0 && sim::Quat(p.rotation).is_finite() && finite3(p.position) && finite3(p.linear_velocity)
        && finite3(p.angular_velocity);
}

bool command_valid(const Set& set, const sim::Command& cmd)
{
    if (cmd.flags & ~(AGES_MOVE_CMDF_EXACT_TAG | AGES_MOVE_CMDF_REENTER | AGES_MOVE_CMDF_IMMEDIATE)) return false;
    switch (cmd.type) {
    case AGES_MOVE_CMD_MODIFIER_CANCEL: return cmd.target != 0;
    case AGES_MOVE_CMD_CANCEL_TAG: return cmd.tag != 0;
    case AGES_MOVE_CMD_SET_MODE: return set.view.find_mode(cmd.mode) >= 0;
    case AGES_MOVE_CMD_LAYERED_MOVE:
    case AGES_MOVE_CMD_INSTANT_EFFECT:
    case AGES_MOVE_CMD_MODIFIER_ADD: break;
    default: return false;
    }
    const uint32_t size = params_size(cmd.type, cmd.kind);
    if (!size || cmd.param_size != size) return false;

    if (cmd.type == AGES_MOVE_CMD_MODIFIER_ADD)
        return cmd.read<ages_move_stance_params>().stance == AGES_MOVE_STANCE_CROUCH;
    if (cmd.type == AGES_MOVE_CMD_INSTANT_EFFECT) {
        if (cmd.kind == AGES_MOVE_EFFECT_TELEPORT) {
            const auto p = cmd.read<ages_move_teleport_params>();
            return finite3(p.target_location) && sim::Quat(p.target_rotation).is_finite();
        }
        if (cmd.kind == AGES_MOVE_EFFECT_JUMP_IMPULSE) return finite(cmd.read<ages_move_jump_effect_params>().upwards_speed);
        const auto p = cmd.read<ages_move_apply_velocity_params>();
        return finite3(p.velocity) && mode_ok(set, p.force_mode);
    }
    // Layered moves all start with size, version, common.
    struct Head {
        uint32_t size, version;
        ages_move_layered_common common;
    };
    if (!common_valid(cmd.read<Head>().common)) return false;
    switch (cmd.kind) {
    case AGES_MOVE_LAYERED_LINEAR_VELOCITY: {
        const auto p = cmd.read<ages_move_linear_velocity_params>();
        return finite3(p.velocity) && curve_ok(set, p.magnitude_curve, 1);
    }
    case AGES_MOVE_LAYERED_JUMP_IMPULSE: return finite(cmd.read<ages_move_jump_impulse_params>().upwards_speed);
    case AGES_MOVE_LAYERED_JUMP_TO: {
        const auto p = cmd.read<ages_move_jump_to_params>();
        return finite(p.jump_distance) && finite(p.jump_height) && sim::Quat(p.jump_rotation).is_finite()
            && curve_ok(set, p.path_offset_curve, 3) && curve_ok(set, p.time_mapping_curve, 1);
    }
    case AGES_MOVE_LAYERED_MOVE_TO: {
        const auto p = cmd.read<ages_move_move_to_params>();
        return finite3(p.start_location) && finite3(p.target_location) && curve_ok(set, p.path_offset_curve, 3)
            && curve_ok(set, p.time_mapping_curve, 1);
    }
    case AGES_MOVE_LAYERED_RADIAL_IMPULSE: {
        const auto p = cmd.read<ages_move_radial_impulse_params>();
        return finite3(p.location) && finite(p.radius) && finite(p.magnitude) && finite3(p.fixed_world_direction)
            && curve_ok(set, p.distance_falloff_curve, 1) && curve_ok(set, p.magnitude_curve, 1);
    }
    case AGES_MOVE_LAYERED_LAUNCH: {
        const auto p = cmd.read<ages_move_launch_params>();
        return finite3(p.launch_velocity) && mode_ok(set, p.force_mode);
    }
    case AGES_MOVE_LAYERED_MULTI_JUMP: return finite(cmd.read<ages_move_multi_jump_params>().upwards_speed);
    case AGES_MOVE_LAYERED_ROOT_MOTION: return finite(cmd.read<ages_move_root_motion_params>().scale);
    default: return false;
    }
}

ages_result inputs_write(ages_plugin_ctx* ctx, const ages_move_input_write* inputs, uint32_t count)
{
    if (!ctx || (count && !inputs)) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        ages_result r = AGES_OK;
        Character* c = ctx->character(inputs[i].character.id);
        if (!c) r = AGES_ERR_INVALID_HANDLE;
        PendingInput p = {};
        if (r == AGES_OK) {
            p.input = inputs[i].input;
            const int64_t next = next_open_tick(*c->world);
            p.tick = inputs[i].tick == AGES_MOVE_NO_TICK ? next : inputs[i].tick;
            if (p.tick < next || !input_valid(p.input) || !fix_quat(p.input.control_rotation)
                || !fix_quat(p.input.root_motion_rotation))
                r = AGES_ERR_INVALID_ARG;
        }
        if (r == AGES_OK) {
            uint32_t at = 0;
            while (at < c->inputs.size() && c->inputs[at].tick < p.tick) ++at;
            if (at < c->inputs.size() && c->inputs[at].tick == p.tick) c->inputs[at] = p;
            else if (c->inputs.size() >= kMaxPendingInputs) r = AGES_ERR_STATE;
            else if (!c->inputs.insert(at, p)) r = AGES_ERR_OUT_OF_MEMORY;
        }
        if (first == AGES_OK) first = r;
    }
    return first;
}

ages_result commands_queue(ages_plugin_ctx* ctx, const ages_move_command* commands, uint32_t count, uint32_t* out_ids)
{
    if (!ctx || (count && !commands)) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        if (out_ids) out_ids[i] = 0;
        const ages_move_command& in = commands[i];
        ages_result r = AGES_OK;
        Character* c = ctx->character(in.character.id);
        if (!c) r = AGES_ERR_INVALID_HANDLE;
        PendingCommand p;
        memset(static_cast<void*>(&p), 0, sizeof(p));
        if (r == AGES_OK) {
            sim::Command& cmd = p.cmd;
            cmd.type = in.type;
            cmd.kind = in.kind;
            cmd.tag = in.tag;
            cmd.mode = in.mode;
            cmd.target = in.target;
            cmd.flags = in.flags;
            const uint32_t size = params_size(in.type, in.kind);
            if (size) {
                uint32_t head[2] = {0, 0};
                if (in.params) memcpy(head, in.params, sizeof(head));
                if (!in.params || head[0] < size || head[1] == 0) r = AGES_ERR_INVALID_ARG;
                else {
                    cmd.param_size = size;
                    memcpy(cmd.params, in.params, size);
                    memcpy(cmd.params, &size, sizeof(size));
                }
            }
            if (r == AGES_OK && !command_valid(*c->set, cmd)) r = AGES_ERR_INVALID_ARG;
        }
        if (r == AGES_OK) {
            const int64_t next = next_open_tick(*c->world);
            p.tick = in.tick == AGES_MOVE_NO_TICK || in.tick < next ? next : in.tick;
            uint32_t at = 0, same = 0;
            while (at < c->commands.size() && c->commands[at].tick <= p.tick) {
                if (c->commands[at].tick == p.tick) ++same;
                ++at;
            }
            const bool has_id = p.cmd.type == AGES_MOVE_CMD_LAYERED_MOVE || p.cmd.type == AGES_MOVE_CMD_MODIFIER_ADD;
            if (has_id) p.cmd.id = c->next_id;
            if (same >= AGES_MOVE_MAX_COMMANDS_PER_TICK || c->commands.size() >= kMaxPendingCommands)
                r = AGES_ERR_STATE;
            else if (!c->commands.insert(at, p))
                r = AGES_ERR_OUT_OF_MEMORY;
            else if (has_id) {
                c->next_id = c->next_id + 1 >= sim::kSimIdBit ? 1u : c->next_id + 1;
                if (out_ids) out_ids[i] = p.cmd.id;
            }
        }
        if (first == AGES_OK) first = r;
    }
    return first;
}

ages_result bodies_write(ages_plugin_ctx* ctx, ages_move_world world, int64_t tick, const ages_move_body_pose* poses,
                         uint32_t count)
{
    if (!ctx || (count && !poses) || count > AGES_MOVE_MAX_BODIES) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world.id);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const int64_t next = next_open_tick(*w);
    if (tick == AGES_MOVE_NO_TICK) tick = next;
    if (tick < next) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        ages_move_body_pose p = poses[i];
        p._pad0 = p._pad1 = p._pad2 = 0;
        ages_result r = AGES_OK;
        if (!body_pose_valid(p) || !fix_quat(p.rotation)) {
            r = AGES_ERR_INVALID_ARG;
        } else if (tick == next) {
            // The registry is only copied at tick_begin, so this cannot touch a running tick.
            uint32_t lo = 0, hi = w->bodies.size();
            while (lo < hi) {
                const uint32_t mid = (lo + hi) / 2;
                if (w->bodies[mid].body < p.body) lo = mid + 1;
                else hi = mid;
            }
            if (lo < w->bodies.size() && w->bodies[lo].body == p.body) w->bodies[lo] = p;
            else if (w->bodies.size() >= AGES_MOVE_MAX_BODIES) r = AGES_ERR_STATE;
            else if (!w->bodies.insert(lo, p)) r = AGES_ERR_OUT_OF_MEMORY;
        } else {
            const PendingBody pending = {tick, p};
            if (w->pending_bodies.size() >= AGES_MOVE_MAX_BODIES) r = AGES_ERR_STATE;
            else if (!w->pending_bodies.push(pending)) r = AGES_ERR_OUT_OF_MEMORY;
        }
        if (first == AGES_OK) first = r;
    }
    return first;
}

}  // namespace move
}  // namespace ages
