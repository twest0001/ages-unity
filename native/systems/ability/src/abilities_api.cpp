// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The ability and cue entries of the function table: argument and handle checks,
// then the rules in epic/src. Work an item defers (tag triggers, passives) runs
// before the next item.
#include <math.h>

#include "abilities_iface.hpp"
#include "iface_abilities.hpp"
#include "iface_cues.hpp"

namespace ages {
namespace ab {

namespace {

// A world a MAIN call may mutate.
ages_result open_main(ages_plugin_ctx* ctx, ages_ab_world world, const void* items, uint32_t count, World** out)
{
    World* w = ctx ? world_from(ctx, world) : nullptr;
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (count && !items) return AGES_ERR_INVALID_ARG;
    if (w->in_range) return AGES_ERR_STATE;
    *out = w;
    return AGES_OK;
}

// Tag reactions of one actor and everything they queued.
void settle(World& w, uint64_t actor)
{
    if (Actor* a = actor_from(w, actor)) actor_tags_process(w, *a);
    run_queue(w);
}

ages_result AGES_CALL grant(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_grant_desc* descs, uint32_t count,
                            ages_ab_grant* out)
{
    World* w = nullptr;
    const ages_result res = open_main(ctx, world, descs, count, &w);
    if (res < 0) return res;
    if (count && !out) return AGES_ERR_INVALID_ARG;
    if (w->desc.net_mode == AGES_AB_NET_CLIENT) return AGES_ERR_STATE;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_ab_grant_desc& d = descs[i];
        out[i].id = 0;
        Actor* a = actor_from(*w, d.actor.id);
        const Asset* def = w->ctx->find(d.def, AGES_AB_ASSET_ABILITY);
        if (!a || !def || !isfinite(d.level) || d.dynamic_tags.count > AGES_TAG_SET_MAX) {
            logf(*w->ctx, AGES_LOG_WARN, "abilities_grant item %u refused (actor, definition or value)", i);
            continue;
        }
        GiveParams p;
        p.def = def;
        p.source_object = d.source_object;
        p.level = d.level;
        p.input_id = d.input_id;
        p.flags = d.flags & AGES_AB_GRANT_ACTIVATE_ONCE;
        p.dynamic_tags = d.dynamic_tags;
        out[i].id = abilities_give(*w, *a, p, false);
        settle(*w, d.actor.id);
    }
    return AGES_OK;
}

ages_result AGES_CALL remove(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_grant* grants, uint32_t count,
                             uint32_t flags)
{
    World* w = nullptr;
    const ages_result res = open_main(ctx, world, grants, count, &w);
    if (res < 0) return res;
    if (w->desc.net_mode == AGES_AB_NET_CLIENT) return AGES_ERR_STATE;
    for (uint32_t i = 0; i < count; ++i) {
        Actor* a = nullptr;
        if (!grant_find(*w, grants[i].id, &a)) continue;
        const uint64_t actor = a->handle;
        abilities_clear(*w, grants[i].id, (flags & AGES_AB_REMOVE_ON_END) != 0);
        settle(*w, actor);
    }
    return AGES_OK;
}

ages_result AGES_CALL set_level(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_grant grant_id, float level)
{
    World* w = nullptr;
    const ages_result res = open_main(ctx, world, nullptr, 0, &w);
    if (res < 0) return res;
    if (!isfinite(level)) return AGES_ERR_INVALID_ARG;
    Grant* g = grant_find(*w, grant_id.id, nullptr);
    if (!g) return AGES_ERR_INVALID_HANDLE;
    g->level = level;
    return AGES_OK;
}

ages_result AGES_CALL grant_info(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_grant grant_id,
                                 ages_ab_grant_info* out)
{
    World* w = ctx ? world_from(ctx, world) : nullptr;
    if (!out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    Actor* a = nullptr;
    const Grant* g = w ? grant_find(*w, grant_id.id, &a) : nullptr;
    if (!g) return AGES_ERR_INVALID_HANDLE;
    out->version = AGES_AB_GRANT_INFO_VERSION;
    out->def = g->def->id;
    out->actor.id = a->handle;
    out->level = g->level;
    out->input_id = g->input_id;
    out->active_count = g->active_count;
    out->flags = g->flags & (AGES_AB_GRANT_ACTIVATE_ONCE | AGES_AB_GRANT_PENDING_REMOVE);
    if (g->flags & kGrantClearPending) out->flags |= AGES_AB_GRANT_PENDING_REMOVE;
    out->net_id = g->net_id;
    return AGES_OK;
}

ages_result AGES_CALL grants_list(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor, ages_ab_grant* out,
                                  uint32_t capacity, uint32_t* out_count)
{
    World* w = ctx ? world_from(ctx, world) : nullptr;
    const Actor* a = w ? actor_from(*w, actor.id) : nullptr;
    if (!a) return AGES_ERR_INVALID_HANDLE;
    if (!out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *out_count = a->grants.size();
    if (a->grants.size() > capacity) return AGES_ERR_BUFFER_TOO_SMALL;
    for (uint32_t i = 0; i < a->grants.size(); ++i) out[i].id = a->grants[i].handle;
    return AGES_OK;
}

ages_result AGES_CALL can_activate(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_grant grant_id,
                                   ages_ab_can_activate* out)
{
    World* w = ctx ? world_from(ctx, world) : nullptr;
    if (!out) return AGES_ERR_INVALID_ARG;
    Actor* a = nullptr;
    const Grant* g = w ? grant_find(*w, grant_id.id, &a) : nullptr;
    if (!g) return AGES_ERR_INVALID_HANDLE;
    abilities_check(*w, *a, *g, out, nullptr);
    return AGES_OK;
}

ages_result AGES_CALL try_activate(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_activate_req* reqs,
                                   uint32_t count, ages_ab_activate_result* out)
{
    World* w = nullptr;
    const ages_result res = open_main(ctx, world, reqs, count, &w);
    if (res < 0) return res;
    if (count && !out) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_ab_activate_req& q = reqs[i];
        uint64_t actor = q.actor.id;
        if (q.mode == AGES_AB_ACTIVATE_BY_GRANT) {
            Actor* a = nullptr;
            if (grant_find(*w, q.grant.id, &a)) actor = a->handle;
        }
        if (q.tags.count > AGES_TAG_SET_MAX) {
            out[i] = {};
            out[i].result = AGES_AB_ACT_FAILED_INVALID;
            continue;
        }
        abilities_try(*w, q, &out[i]);
        settle(*w, actor);
    }
    return AGES_OK;
}

ages_result AGES_CALL commit(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_activation* acts, uint32_t count,
                             uint32_t flags, int32_t* out)
{
    World* w = nullptr;
    const ages_result res = open_main(ctx, world, acts, count, &w);
    if (res < 0) return res;
    if (count && !out) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        Actor* a = nullptr;
        const uint64_t actor = activation_find(*w, acts[i].id, &a) ? a->handle : 0;
        out[i] = abilities_commit_one(*w, acts[i].id, flags);
        if (actor) settle(*w, actor);
    }
    return AGES_OK;
}

ages_result AGES_CALL end(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_activation* acts, uint32_t count,
                          uint32_t flags)
{
    World* w = nullptr;
    const ages_result res = open_main(ctx, world, acts, count, &w);
    if (res < 0) return res;
    for (uint32_t i = 0; i < count; ++i) {
        Actor* a = nullptr;
        if (!activation_find(*w, acts[i].id, &a)) continue;
        const uint64_t actor = a->handle;
        abilities_end_one(*w, acts[i].id, (flags & AGES_AB_END_CANCELLED) != 0);
        settle(*w, actor);
    }
    return AGES_OK;
}

ages_result AGES_CALL cancel(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_cancel_req* reqs, uint32_t count)
{
    World* w = nullptr;
    const ages_result res = open_main(ctx, world, reqs, count, &w);
    if (res < 0) return res;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_ab_cancel_req& q = reqs[i];
        if (q.with_tags.count > AGES_TAG_SET_MAX || q.without_tags.count > AGES_TAG_SET_MAX) continue;
        abilities_cancel_matching(*w, q.actor.id, tags::Span{q.with_tags.ids, q.with_tags.count},
                                  tags::Span{q.without_tags.ids, q.without_tags.count}, q.ignore.id);
        settle(*w, q.actor.id);
    }
    return AGES_OK;
}

ages_result AGES_CALL activation_info(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_activation id,
                                      ages_ab_activation_info* out)
{
    World* w = ctx ? world_from(ctx, world) : nullptr;
    if (!out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    Actor* a = nullptr;
    const Activation* act = w ? activation_find(*w, id.id, &a) : nullptr;
    const Grant* g = act ? grant_find(*w, act->grant, nullptr) : nullptr;
    if (!g) return AGES_ERR_INVALID_HANDLE;
    out->version = AGES_AB_ACTIVATION_INFO_VERSION;
    out->grant.id = act->grant;
    out->def = g->def->id;
    out->actor.id = a->handle;
    out->pkey = act->pkey;
    out->mode = act->mode;
    out->flags = act->flags;
    out->time_active = float(ability_now(*w) - act->start_time);
    out->level = g->level;
    return AGES_OK;
}

ages_result AGES_CALL activations_list(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor,
                                       ages_ab_activation* out, uint32_t capacity, uint32_t* out_count)
{
    World* w = ctx ? world_from(ctx, world) : nullptr;
    const Actor* a = w ? actor_from(*w, actor.id) : nullptr;
    if (!a) return AGES_ERR_INVALID_HANDLE;
    if (!out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *out_count = a->activations.size();
    if (a->activations.size() > capacity) return AGES_ERR_BUFFER_TOO_SMALL;
    for (uint32_t i = 0; i < a->activations.size(); ++i) out[i].id = a->activations[i].handle;
    return AGES_OK;
}

ages_result AGES_CALL inputs_send(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_input* inputs,
                                  uint32_t count)
{
    World* w = nullptr;
    const ages_result res = open_main(ctx, world, inputs, count, &w);
    if (res < 0) return res;
    for (uint32_t i = 0; i < count; ++i) {
        abilities_input(*w, inputs[i].actor.id, inputs[i].input_id, inputs[i].pressed != 0);
        settle(*w, inputs[i].actor.id);
    }
    return AGES_OK;
}

ages_result AGES_CALL events_send(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_gameplay_event* events,
                                  uint32_t count, uint32_t* out_triggered)
{
    World* w = nullptr;
    const ages_result res = open_main(ctx, world, events, count, &w);
    if (res < 0) return res;
    uint32_t triggered = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_ab_gameplay_event& e = events[i];
        if (e.instigator_tags.count > AGES_TAG_SET_MAX || e.target_tags.count > AGES_TAG_SET_MAX) continue;
        triggered += abilities_event(*w, e);
        settle(*w, e.target.id);
    }
    if (out_triggered) *out_triggered = triggered;
    return AGES_OK;
}

ages_result AGES_CALL inhibit(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor, int32_t inhibited)
{
    World* w = nullptr;
    const ages_result res = open_main(ctx, world, nullptr, 0, &w);
    if (res < 0) return res;
    Actor* a = actor_from(*w, actor.id);
    if (!a) return AGES_ERR_INVALID_HANDLE;
    a->activation_inhibit = inhibited ? 1 : 0;
    return AGES_OK;
}

ages_result AGES_CALL cues_send(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_cue_send* cues, uint32_t count)
{
    World* w = nullptr;
    const ages_result res = open_main(ctx, world, cues, count, &w);
    if (res < 0) return res;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_ab_cue_send& c = cues[i];
        Actor* a = actor_from(*w, c.actor.id);
        if (!a || c.tag == AGES_TAG_NONE) continue;
        CueParams p = {};
        p.instigator = c.instigator;
        p.causer = c.causer;
        p.raw_magnitude = c.raw_magnitude;
        p.normalized_magnitude = c.normalized_magnitude;
        p.level = c.level;
        if (c.flags & AGES_AB_SPEC_HAS_ORIGIN) p.location = c.location;
        if (c.flags & AGES_AB_SPEC_HAS_NORMAL) p.normal = c.normal;
        if (c.op == AGES_AB_CUE_OP_ADD) {
            if (cue_add(*w, *a, c.tag)) {
                cue_emit(*w, *a, kCueOnActive, c.tag, p);
                cue_emit(*w, *a, kCueWhileActive, c.tag, p);
            }
        } else if (c.op == AGES_AB_CUE_OP_REMOVE) {
            if (cue_remove(*w, *a, c.tag)) cue_emit(*w, *a, kCueRemoved, c.tag, p);
        } else if (c.op == AGES_AB_CUE_OP_EXECUTE) {
            cue_emit(*w, *a, kCueExecuted, c.tag, p);
        }
        settle(*w, c.actor.id);
    }
    return AGES_OK;
}

}  // namespace

void abl_api_fill(ages_ability_api& api)
{
    api.abilities_grant = grant;
    api.abilities_remove = remove;
    api.ability_set_level = set_level;
    api.grant_info = grant_info;
    api.grants_list = grants_list;
    api.abilities_can_activate = can_activate;
    api.abilities_try_activate = try_activate;
    api.abilities_commit = commit;
    api.abilities_end = end;
    api.abilities_cancel = cancel;
    api.activation_info = activation_info;
    api.activations_list = activations_list;
    api.inputs_send = inputs_send;
    api.gameplay_events_send = events_send;
    api.activation_inhibit = inhibit;
    api.cues_send = cues_send;
}

}  // namespace ab
}  // namespace ages
