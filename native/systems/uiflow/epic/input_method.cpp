// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/CommonUI/Source/CommonInput/Private/{CommonInputSubsystem.cpp,CommonInputPreprocessor.cpp}
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The current input type: filters, locks and thrash protection. Changes: time is
// Context::now; the thrash lock is a flag rather than a named lock and also ends
// from tick; thrash settings are the engine's defaults.
#include "input_internal.hpp"

namespace ages {
namespace uiflow {
namespace {

constexpr int32_t kThrashLimit = 30;
constexpr double kThrashWindow = 3.0;
constexpr double kThrashCooldown = 1.0;

bool supported(const Player& player, int32_t type) { return (player.desc.supported_inputs & (1u << type)) != 0; }

void emit_input(Context& ctx, Player& player, int32_t type, uint32_t arg)
{
    ages_uiflow_event e{};
    e.type = type;
    e.arg = arg;
    e.user = player.desc.user;
    emit(ctx, player, e);
    player.bar_dirty = 1;
    player.input.last_change = ctx.now;
}

// RecalculateCurrentInputType: the most restrictive (highest) lock wins.
void recalculate(Context& ctx, Player& player)
{
    InputState& in = player.input;
    int32_t locked = in.thrash_locked ? AGES_UIFLOW_INPUT_KBM : -1;
    for (uint32_t i = 0; i < in.locks.size(); ++i)
        if (in.locks[i].input_type > locked) locked = in.locks[i].input_type;
    const int32_t next = locked >= 0 ? locked : in.raw_type;
    if (next == in.current_type) return;
    in.current_type = next;
    emit_input(ctx, player, AGES_UIFLOW_EV_INPUT_METHOD_CHANGED, uint32_t(next));
}

// CheckForInputMethodThrashing: true while the method is locked by it.
bool thrashing(Context& ctx, Player& player, int32_t type)
{
    InputState& in = player.input;
    if (in.thrash_began + kThrashCooldown > ctx.now) return true;
    if (in.thrash_locked) {
        in.thrash_locked = 0;
        recalculate(ctx, player);
    }
    if (type != AGES_UIFLOW_INPUT_KBM && type != AGES_UIFLOW_INPUT_GAMEPAD) {
        in.recent_changes = 0;
        return false;
    }
    if (ctx.now - in.last_change < kThrashWindow) {
        if (++in.recent_changes > kThrashLimit) {
            in.thrash_began = ctx.now;
            in.thrash_locked = 1;
            in.recent_changes = 0;
            recalculate(ctx, player);
            return true;
        }
    } else {
        in.recent_changes = 0;
    }
    return false;
}

// Set or clear a tag by id.
ages_result set_tag(Array<InputTag>& tags, uint32_t id, int32_t type, bool on)
{
    for (uint32_t i = 0; i < tags.size(); ++i)
        if (tags[i].id == id && tags[i].input_type == type) {
            if (!on) tags.remove_at(i);
            return AGES_OK;
        }
    if (!on) return AGES_OK;
    if (tags.size() >= kMaxInputTags || !tags.push({ id, type })) return AGES_ERR_OUT_OF_MEMORY;
    return AGES_OK;
}

}  // namespace

bool input_filtered(const Player& player, int32_t type)
{
    for (uint32_t i = 0; i < player.input.filters.size(); ++i)
        if (player.input.filters[i].input_type == type) return true;
    return false;
}

void set_input_type(Context& ctx, Player& player, int32_t type)
{
    InputState& in = player.input;
    if ((in.raw_type == type && !in.thrash_locked) || !supported(player, type)) return;
    in.raw_type = type;
    if (!thrashing(ctx, player, type)) recalculate(ctx, player);
}

ages_result input_player_init(Context& ctx, Player& player)
{
    if (player.desc.catalog_id && !catalog_of(ctx, player.desc.catalog_id)) return AGES_ERR_NOT_FOUND;
    player.input.raw_type = player.desc.initial_input;
    player.input.current_type = player.desc.initial_input;
    player.input.family_id = player.desc.family_id;
    return AGES_OK;
}

ages_result input_pointer(Context& ctx, Player& player, int32_t input_type, float magnitude, int32_t* out_blocked)
{
    if (magnitude <= 0.0f) return AGES_OK;
    if (input_filtered(player, input_type)) {
        *out_blocked = 1;
        return AGES_OK;
    }
    set_input_type(ctx, player, input_type);
    return AGES_OK;
}

ages_result input_hardware(Context& ctx, Player& player, uint32_t hardware_id)
{
    player.input.hardware_id = hardware_id;
    const Catalog* c = catalog_of(ctx, player.desc.catalog_id);
    uint32_t family = player.desc.family_id;
    if (c)
        for (uint32_t i = 0; i < c->header->rule_count; ++i)
            if (c->rules[i].hardware_id == hardware_id) {
                family = c->rules[i].family_id;
                break;
            }
    if (family == player.input.family_id) return AGES_OK;
    holds_cancel_all(ctx, player);
    player.input.family_id = family;
    emit_input(ctx, player, AGES_UIFLOW_EV_FAMILY_CHANGED, family);
    return AGES_OK;
}

// SetInputTypeFilter: blocked while any reason blocks it.
ages_result input_filter_set(Context&, Player& player, int32_t input_type, uint32_t reason_id, bool block)
{
    return set_tag(player.input.filters, reason_id, input_type, block);
}

// AddOrRemoveInputTypeLock: one type per lock id.
ages_result input_lock_set(Context& ctx, Player& player, uint32_t lock_id, int32_t input_type, bool locked)
{
    Array<InputTag>& locks = player.input.locks;
    for (uint32_t i = locks.size(); i-- > 0;)
        if (locks[i].id == lock_id) locks.remove_at(i);
    if (locked && supported(player, input_type)) {
        const ages_result r = set_tag(locks, lock_id, input_type, true);
        if (r != AGES_OK) return r;
    }
    recalculate(ctx, player);
    return AGES_OK;
}

void input_tick(Context& ctx, Player& player, float dt)
{
    InputState& in = player.input;
    if (in.thrash_locked && ctx.now >= in.thrash_began + kThrashCooldown) {
        in.thrash_locked = 0;
        recalculate(ctx, player);
    }
    holds_tick(ctx, player, dt);
}

}  // namespace uiflow
}  // namespace ages
