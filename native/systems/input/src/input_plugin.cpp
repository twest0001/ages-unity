// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "input" plugin: descriptor, function table and argument checks. The
// behaviour is in epic/ (ported) and input_assets.cpp.

#include <string.h>

#include "epic/internal/ages/epic/ages_input_epic.h"

using ages::Host;
using ages::HandlePool;
using ages::input::ActionInst;
using ages::input::AppliedContext;
using ages::input::ContextAsset;
using ages::input::KeyState;
using ages::input::Mapping;
using ages::input::Player;
using ages::input::State;

struct ages_plugin_ctx {
    State s;
};

namespace {

constexpr uint32_t kMaxInjections = 1024;
constexpr int32_t kMaxSlot = 63;
constexpr float kPi = 3.14159265f;
constexpr uint32_t kClassMask = AGES_INPUT_KEY_GAMEPAD | AGES_INPUT_KEY_TOUCH | AGES_INPUT_KEY_GESTURE;
constexpr uint32_t kAddMask = AGES_INPUT_ADD_KEEP_HELD_KEYS | AGES_INPUT_ADD_FLUSH;

Player* get_player(ages_plugin_ctx* ctx, ages_input_player h)
{
    return ctx && ctx->s.pool.valid(h.id) ? ctx->s.players[HandlePool::index(h.id)] : nullptr;
}

void rebuild_all(State& s)
{
    for (uint32_t i = 0; i < s.pool.size(); ++i) s.players[s.pool.index_at(i)]->rebuild_pending = true;
}

void apply_add_flags(Player& p, uint32_t flags)
{
    if (flags & AGES_INPUT_ADD_KEEP_HELD_KEYS) p.ignore_held_pending = false;
    if (flags & AGES_INPUT_ADD_FLUSH) p.flush_actions_pending = true;
    p.rebuild_pending = true;
}

template <class T>
ages_result copy_list(const T* src, uint32_t n, T* out, uint32_t capacity, uint32_t* out_count)
{
    if (!out_count || (!out && capacity)) return AGES_ERR_INVALID_ARG;
    *out_count = n;
    const uint32_t copied = n < capacity ? n : capacity;
    if (copied) memcpy(out, src, size_t(copied) * sizeof(T));
    return n > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

// ---- assets ----------------------------------------------------------------

ages_result AGES_CALL api_keys_register(ages_plugin_ctx* ctx, const ages_input_key_desc* keys, uint32_t count)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result r = ages::input::register_keys(ctx->s, keys, count);
    rebuild_all(ctx->s);
    return r;
}

ages_result AGES_CALL api_action_register(ages_plugin_ctx* ctx, uint32_t action_id, const void* blob, uint64_t size)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result r = ages::input::register_action(ctx->s, action_id, blob, size);
    if (r == AGES_OK) rebuild_all(ctx->s);
    return r;
}

ages_result AGES_CALL api_action_unregister(ages_plugin_ctx* ctx, uint32_t action_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result r = ages::input::unregister_action(ctx->s, action_id);
    if (r == AGES_OK) rebuild_all(ctx->s);
    return r;
}

ages_result AGES_CALL api_context_register(ages_plugin_ctx* ctx, uint32_t context_id, const void* blob, uint64_t size)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result r = ages::input::register_context(ctx->s, context_id, blob, size);
    if (r == AGES_OK) rebuild_all(ctx->s);
    return r;
}

ages_result AGES_CALL api_context_unregister(ages_plugin_ctx* ctx, uint32_t context_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result r = ages::input::unregister_context(ctx->s, context_id);
    if (r != AGES_OK) return r;
    for (uint32_t i = 0; i < ctx->s.pool.size(); ++i) {
        Player& p = *ctx->s.players[ctx->s.pool.index_at(i)];
        for (uint32_t k = p.contexts.size(); k-- > 0;)
            if (p.contexts[k].context_id == context_id) p.contexts.remove_at(k);
    }
    rebuild_all(ctx->s);
    return AGES_OK;
}

// ---- players ---------------------------------------------------------------

ages_result AGES_CALL api_player_create(ages_plugin_ctx* ctx, ages_input_player* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    State& s = ctx->s;
    if (s.pool.size() >= AGES_INPUT_MAX_PLAYERS) return AGES_ERR_OUT_OF_MEMORY;
    const uint64_t id = s.pool.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = HandlePool::index(id);
    Player* p = nullptr;
    if (index < s.players.size() || s.players.resize(index + 1)) p = s.host.create<Player>();
    if (!p) {
        s.pool.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ages::input::init_player(*p, s.host);
    p->id = id;
    s.players[index] = p;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL api_player_destroy(ages_plugin_ctx* ctx, ages_input_player h)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    ctx->s.players[HandlePool::index(h.id)] = nullptr;
    ctx->s.host.destroy(p);
    ctx->s.pool.free(h.id);
    return AGES_OK;
}

ages_result AGES_CALL api_player_add_context(ages_plugin_ctx* ctx, ages_input_player h, uint32_t context_id,
                                             int32_t priority, uint32_t flags)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (flags & ~kAddMask) return AGES_ERR_INVALID_ARG;
    const ContextAsset* c = ages::input::find_context(ctx->s, context_id);
    if (!c) return AGES_ERR_NOT_FOUND;
    for (AppliedContext& a : p->contexts) {
        if (a.context_id != context_id) continue;
        if (c->header->flags & AGES_INPUT_CONTEXT_COUNT_REGISTRATIONS) {
            ++a.registrations;  // priority stays that of the first add
            return AGES_OK;
        }
        a.priority = priority;
        apply_add_flags(*p, flags);
        return AGES_OK;
    }
    if (p->contexts.size() >= AGES_INPUT_MAX_CONTEXTS_PER_PLAYER ||
        !p->contexts.push(AppliedContext{context_id, priority, 1}))
        return AGES_ERR_OUT_OF_MEMORY;
    apply_add_flags(*p, flags);
    return AGES_OK;
}

ages_result AGES_CALL api_player_remove_context(ages_plugin_ctx* ctx, ages_input_player h, uint32_t context_id,
                                                uint32_t flags)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (flags & ~kAddMask) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < p->contexts.size(); ++i) {
        if (p->contexts[i].context_id != context_id) continue;
        const ContextAsset* c = ages::input::find_context(ctx->s, context_id);
        if (c && (c->header->flags & AGES_INPUT_CONTEXT_COUNT_REGISTRATIONS) && --p->contexts[i].registrations > 0)
            return AGES_OK;
        p->contexts.remove_at(i);
        apply_add_flags(*p, flags);
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL api_player_clear_contexts(ages_plugin_ctx* ctx, ages_input_player h)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    p->contexts.clear();
    p->rebuild_pending = true;
    return AGES_OK;
}

ages_result AGES_CALL api_player_context_priority(ages_plugin_ctx* ctx, ages_input_player h, uint32_t context_id,
                                                  int32_t* out)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (!out) return AGES_ERR_INVALID_ARG;
    for (const AppliedContext& a : p->contexts) {
        if (a.context_id == context_id) {
            *out = a.priority;
            return AGES_OK;
        }
    }
    return AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL api_player_set_mode(ages_plugin_ctx* ctx, ages_input_player h, const uint32_t* tags,
                                          uint32_t tag_count, const uint32_t* expanded, uint32_t expanded_count)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if ((!tags && tag_count) || (!expanded && expanded_count) || tag_count > AGES_INPUT_MAX_MODE_TAGS ||
        expanded_count > AGES_INPUT_MAX_MODE_TAGS)
        return AGES_ERR_INVALID_ARG;
    p->mode_tags.clear();
    p->mode_expanded.clear();
    if (!p->mode_tags.append(tags, tag_count) || !p->mode_expanded.append(expanded, expanded_count))
        return AGES_ERR_OUT_OF_MEMORY;
    p->rebuild_pending = true;
    return AGES_OK;
}

ages_result AGES_CALL api_player_set_params(ages_plugin_ctx* ctx, ages_input_player h,
                                            const ages_input_player_params* params)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (!params || params->size < sizeof(*params)) return AGES_ERR_INVALID_ARG;
    if (params->version != AGES_INPUT_PLAYER_PARAMS_VERSION) return AGES_ERR_VERSION;
    if (!(params->fov > 0.f && params->fov < kPi) || !__builtin_isfinite(params->time_dilation) ||
        params->time_dilation < 0.f || (params->flags & ~AGES_INPUT_PLAYER_PAUSED))
        return AGES_ERR_INVALID_ARG;
    p->params = *params;
    p->params.size = sizeof(*params);
    return AGES_OK;
}

ages_result AGES_CALL api_player_flush(ages_plugin_ctx* ctx, ages_input_player h)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    for (KeyState& k : p->keys) {
        if (!k.down && k.raw[0] == 0.f && k.raw[1] == 0.f && k.raw[2] == 0.f) continue;
        k.down = 0;
        k.raw[0] = k.raw[1] = k.raw[2] = 0.f;
        if (k.released < 255) ++k.released;
    }
    return AGES_OK;
}

// ---- frame -----------------------------------------------------------------

// The player's state of a key, created in id order. Null when out of room.
KeyState* key_state(Player& p, uint32_t key_id)
{
    uint32_t at = 0;
    while (at < p.keys.size() && p.keys[at].key_id < key_id) ++at;
    if (at < p.keys.size() && p.keys[at].key_id == key_id) return &p.keys[at];
    KeyState k{};
    k.key_id = key_id;
    if (p.keys.size() >= AGES_INPUT_MAX_KEYS || !p.keys.insert(at, k)) return nullptr;
    return &p.keys[at];
}

ages_result AGES_CALL api_player_submit(ages_plugin_ctx* ctx, ages_input_player h, const ages_input_key_event* events,
                                        uint32_t count)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (!events && count) return AGES_ERR_INVALID_ARG;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_input_key_event& e = events[i];
        const ages_input_key_desc* d = ages::input::find_key(ctx->s, e.key_id);
        if (!d || e.kind > AGES_INPUT_EVENT_VALUE || !__builtin_isfinite(e.value[0]) ||
            !__builtin_isfinite(e.value[1]) || !__builtin_isfinite(e.value[2])) {
            if (result == AGES_OK) result = d ? AGES_ERR_INVALID_ARG : AGES_ERR_NOT_FOUND;
            continue;
        }
        KeyState* k = key_state(*p, e.key_id);
        if (!k) return AGES_ERR_OUT_OF_MEMORY;
        if (e.kind == AGES_INPUT_EVENT_PRESS) {
            const bool plain = e.value[0] == 0.f && e.value[1] == 0.f && e.value[2] == 0.f;
            for (int c = 0; c < 3; ++c) k->raw[c] = k->pressed_value[c] = plain ? (c == 0 ? 1.f : 0.f) : e.value[c];
            k->down = 1;
            if (k->pressed < 255) ++k->pressed;
        } else if (e.kind == AGES_INPUT_EVENT_RELEASE) {
            k->raw[0] = k->raw[1] = k->raw[2] = 0.f;
            k->down = 0;
            if (k->released < 255) ++k->released;
        } else {
            const bool delta = (d->flags & AGES_INPUT_KEY_DELTA) != 0;
            for (int c = 0; c < 3; ++c) k->raw[c] = delta ? k->raw[c] + e.value[c] : e.value[c];
        }
    }
    return result;
}

bool valid_injection(const State& s, const ages_input_injection& in)
{
    return ages::input::find_action(s, in.action_id) && __builtin_isfinite(in.value[0]) &&
           __builtin_isfinite(in.value[1]) && __builtin_isfinite(in.value[2]);
}

ages_result AGES_CALL api_inject(ages_plugin_ctx* ctx, ages_input_player h, const ages_input_injection* injections,
                                 uint32_t count)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (!injections && count) return AGES_ERR_INVALID_ARG;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        if (!valid_injection(ctx->s, injections[i])) {
            if (result == AGES_OK) result = AGES_ERR_INVALID_ARG;
            continue;
        }
        if (p->injected.size() >= kMaxInjections || !p->injected.push(injections[i])) return AGES_ERR_OUT_OF_MEMORY;
    }
    return result;
}

ages_result AGES_CALL api_inject_start(ages_plugin_ctx* ctx, ages_input_player h, const ages_input_injection* in)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (!in || !valid_injection(ctx->s, *in)) return AGES_ERR_INVALID_ARG;
    for (ages_input_injection& c : p->continuous) {
        if (c.action_id == in->action_id) {
            c = *in;
            return AGES_OK;
        }
    }
    if (p->continuous.size() >= kMaxInjections || !p->continuous.push(*in)) return AGES_ERR_OUT_OF_MEMORY;
    return AGES_OK;
}

ages_result AGES_CALL api_inject_stop(ages_plugin_ctx* ctx, ages_input_player h, uint32_t action_id)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    for (uint32_t i = 0; i < p->continuous.size(); ++i) {
        if (p->continuous[i].action_id == action_id) {
            p->continuous.remove_at(i);
            return AGES_OK;
        }
    }
    return AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL api_update(ages_plugin_ctx* ctx, float dt)
{
    if (!ctx || !__builtin_isfinite(dt) || dt < 0.f) return AGES_ERR_INVALID_ARG;
    State& s = ctx->s;
    s.events.clear();
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < s.pool.size(); ++i) {
        const ages_result r = ages::input::evaluate_player(s, *s.players[s.pool.index_at(i)], dt);
        if (result == AGES_OK) result = r;
    }
    return result;
}

// ---- reads -----------------------------------------------------------------

ages_result AGES_CALL api_events(ages_plugin_ctx* ctx, ages_input_event* out, uint32_t capacity, uint32_t* out_count)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return copy_list(ctx->s.events.data(), ctx->s.events.size(), out, capacity, out_count);
}

void fill_state(const ActionInst& a, ages_input_action_state* out)
{
    memset(out, 0, sizeof(*out));
    out->action_id = a.action_id;
    out->value_type = a.value.type;
    out->events = a.events;
    out->trigger_state = a.last_state;
    for (int c = 0; c < 3; ++c) out->value[c] = a.value.v[c];
    out->elapsed = a.elapsed;
    out->triggered = a.triggered;
}

ages_result AGES_CALL api_action_state(ages_plugin_ctx* ctx, ages_input_player h, uint32_t action_id,
                                       ages_input_action_state* out)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (!out) return AGES_ERR_INVALID_ARG;
    for (const ActionInst& a : p->actions) {
        if (a.action_id == action_id) {
            fill_state(a, out);
            return AGES_OK;
        }
    }
    return AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL api_action_states(ages_plugin_ctx* ctx, ages_input_player h, ages_input_action_state* out,
                                        uint32_t capacity, uint32_t* out_count)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (!out_count || (!out && capacity)) return AGES_ERR_INVALID_ARG;
    const uint32_t n = p->actions.size();
    *out_count = n;
    for (uint32_t i = 0; i < n && i < capacity; ++i) fill_state(p->actions[i], &out[i]);
    return n > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result AGES_CALL api_mappings(ages_plugin_ctx* ctx, ages_input_player h, ages_input_mapping_info* out,
                                   uint32_t capacity, uint32_t* out_count)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (!out_count || (!out && capacity)) return AGES_ERR_INVALID_ARG;
    const uint32_t n = p->mappings.size();
    *out_count = n;
    for (uint32_t i = 0; i < n && i < capacity; ++i) {
        const Mapping& m = p->mappings[i];
        out[i] = ages_input_mapping_info{m.context_id,  m.action_id,  m.key_id,    m.name_id,
                                         m.priority,    m.trig_count, m.mod_count, m.flags & 0xFFFFu};
    }
    return n > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

// ---- remapping ---------------------------------------------------------------

ages_result AGES_CALL api_profile_set(ages_plugin_ctx* ctx, ages_input_player h, uint32_t profile_id)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    p->profile_id = profile_id;
    p->rebuild_pending = true;
    return AGES_OK;
}

// <0, 0, >0 as the override `a` orders before, at or after the slot.
int compare_slot(const ages_input_remap& a, uint32_t profile_id, uint32_t name_id, uint32_t device_class, int32_t slot)
{
    if (a.profile_id != profile_id) return a.profile_id < profile_id ? -1 : 1;
    if (a.name_id != name_id) return a.name_id < name_id ? -1 : 1;
    if (a.device_class != device_class) return a.device_class < device_class ? -1 : 1;
    if (a.slot != slot) return a.slot < slot ? -1 : 1;
    return 0;
}

ages_result AGES_CALL api_remap_set(ages_plugin_ctx* ctx, ages_input_player h, const ages_input_remap* remap)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (!remap || remap->name_id == AGES_INPUT_NONE || remap->slot < 0 || remap->slot > kMaxSlot ||
        (remap->device_class & ~kClassMask))
        return AGES_ERR_INVALID_ARG;
    if (remap->key_id != AGES_INPUT_NONE) {
        if (!ages::input::find_key(ctx->s, remap->key_id)) return AGES_ERR_NOT_FOUND;
        if (ages::input::device_class(ctx->s, remap->key_id) != remap->device_class) return AGES_ERR_INVALID_ARG;
    }
    uint32_t at = 0;
    int order = 1;
    for (; at < p->remaps.size(); ++at) {
        order = compare_slot(p->remaps[at], remap->profile_id, remap->name_id, remap->device_class, remap->slot);
        if (order >= 0) break;
    }
    if (at < p->remaps.size() && order == 0) p->remaps[at] = *remap;
    else if (p->remaps.size() >= AGES_INPUT_MAX_REMAPS || !p->remaps.insert(at, *remap))
        return AGES_ERR_OUT_OF_MEMORY;
    p->rebuild_pending = true;
    return AGES_OK;
}

ages_result AGES_CALL api_remap_clear(ages_plugin_ctx* ctx, ages_input_player h, uint32_t profile_id, uint32_t name_id,
                                      int32_t slot, uint32_t device_class)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    for (uint32_t i = 0; i < p->remaps.size(); ++i) {
        if (compare_slot(p->remaps[i], profile_id, name_id, device_class, slot) == 0) {
            p->remaps.remove_at(i);
            p->rebuild_pending = true;
            return AGES_OK;
        }
    }
    return AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL api_remap_reset(ages_plugin_ctx* ctx, ages_input_player h, uint32_t profile_id, uint32_t name_id)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    for (uint32_t i = p->remaps.size(); i-- > 0;) {
        const ages_input_remap& r = p->remaps[i];
        if (r.profile_id == profile_id && (name_id == AGES_INPUT_NONE || r.name_id == name_id)) p->remaps.remove_at(i);
    }
    p->rebuild_pending = true;
    return AGES_OK;
}

ages_result AGES_CALL api_remaps(ages_plugin_ctx* ctx, ages_input_player h, ages_input_remap* out, uint32_t capacity,
                                 uint32_t* out_count)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    return copy_list(p->remaps.data(), p->remaps.size(), out, capacity, out_count);
}

ages_result AGES_CALL api_query_map_key(ages_plugin_ctx* ctx, ages_input_player h, uint32_t context_id,
                                        uint32_t action_id, uint32_t key_id, uint32_t blocking_mask,
                                        ages_input_issue* out, uint32_t capacity, uint32_t* out_count,
                                        int32_t* out_mappable)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (!out_count || !out_mappable || (!out && capacity)) return AGES_ERR_INVALID_ARG;
    return ages::input::query_map_key(ctx->s, *p, context_id, action_id, key_id, blocking_mask, out, capacity,
                                      out_count, out_mappable);
}

ages_result AGES_CALL api_remaps_save(ages_plugin_ctx* ctx, ages_input_player h, const ages_writer* out)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (!out || !out->write) return AGES_ERR_INVALID_ARG;
    return ages::input::save_remaps(ctx->s, *p, out);
}

ages_result AGES_CALL api_remaps_load(ages_plugin_ctx* ctx, ages_input_player h, const void* blob, uint64_t size)
{
    Player* p = get_player(ctx, h);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (!blob) return AGES_ERR_INVALID_ARG;
    return ages::input::load_remaps(ctx->s, *p, blob, size);
}

const ages_input_api kApi = {
    sizeof(ages_input_api),
    AGES_INPUT_API_MINOR,
    api_keys_register,
    api_action_register,
    api_action_unregister,
    api_context_register,
    api_context_unregister,
    api_player_create,
    api_player_destroy,
    api_player_add_context,
    api_player_remove_context,
    api_player_clear_contexts,
    api_player_context_priority,
    api_player_set_mode,
    api_player_set_params,
    api_player_flush,
    api_player_submit,
    api_inject,
    api_inject_start,
    api_inject_stop,
    api_update,
    api_events,
    api_action_state,
    api_action_states,
    api_mappings,
    api_profile_set,
    api_remap_set,
    api_remap_clear,
    api_remap_reset,
    api_remaps,
    api_query_map_key,
    api_remaps_save,
    api_remaps_load,
};

// ---- descriptor ------------------------------------------------------------

ages_result AGES_CALL plugin_init(const ages_host_api* api, ages_plugin_ctx** out_ctx)
{
    if (!api || !out_ctx || !api->mem_alloc || !api->mem_free || !api->space) return AGES_ERR_INVALID_ARG;
    const Host host(api);
    ages_plugin_ctx* ctx = host.create<ages_plugin_ctx>();
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    State& s = ctx->s;
    s.host = host;
    s.keys.init(host, AGES_MEM_ASSET);
    s.actions.init(host, AGES_MEM_ASSET);
    s.contexts.init(host, AGES_MEM_ASSET);
    s.pool.init(host, AGES_INPUT_MAX_PLAYERS);
    s.players.init(host);
    s.events.init(host);
    *out_ctx = ctx;
    return AGES_OK;
}

void AGES_CALL plugin_shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    State& s = ctx->s;
    const Host host = s.host;
    for (uint32_t i = 0; i < s.pool.size(); ++i) host.destroy(s.players[s.pool.index_at(i)]);
    ages::input::free_assets(s);
    host.destroy(ctx);
}

ages_result AGES_CALL plugin_state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    return ages::input::save_state(ctx->s, out);
}

ages_result AGES_CALL plugin_state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    return ages::input::load_state(ctx->s, blob, size);
}

ages_result AGES_CALL plugin_query(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    const struct {
        const char* key;
        int64_t value;
    } limits[] = {
        {"max_players", AGES_INPUT_MAX_PLAYERS},
        {"max_keys", AGES_INPUT_MAX_KEYS},
        {"max_actions", AGES_INPUT_MAX_ACTIONS},
        {"max_contexts", AGES_INPUT_MAX_CONTEXTS},
        {"max_contexts_per_player", AGES_INPUT_MAX_CONTEXTS_PER_PLAYER},
        {"max_mappings_per_player", AGES_INPUT_MAX_MAPPINGS_PER_PLAYER},
        {"max_remaps", AGES_INPUT_MAX_REMAPS},
    };
    for (const auto& l : limits) {
        if (strcmp(l.key, key) == 0) {
            *out = l.value;
            return AGES_OK;
        }
    }
    return AGES_ERR_NOT_FOUND;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "input", AGES_BUILD_ID, AGES_INPUT_API_MAJOR, AGES_INPUT_API_MINOR,
    AGES_INPUT_STATE_SCHEMA, AGES_INPUT_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_DEBUG_SNAPSHOT,
    plugin_init, plugin_shutdown, plugin_state_save, plugin_state_load, plugin_query, &kApi,
};

}  // namespace

AGES_PLUGIN_ENTRY(input) { return host_abi_major == AGES_ABI_MAJOR ? &kDesc : nullptr; }
