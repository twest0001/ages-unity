// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Prediction journal, network messages and the hooks the runtime calls.
// Replicated actor state is in net_state.cpp; key semantics and the policy
// rules are in epic/src/prediction.cpp.
#include "abilities_iface.hpp"
#include "iface_abilities.hpp"
#include "iface_cues.hpp"
#include "iface_effects.hpp"
#include "net.hpp"

namespace ages {
namespace ab {

namespace {

bool is_client(const World& w) { return w.desc.net_mode == AGES_AB_NET_CLIENT; }
bool is_server(const World& w) { return w.desc.net_mode == AGES_AB_NET_SERVER; }
bool is_server_key(const ages_ab_pkey& k) { return (k.flags & AGES_AB_PKEY_SERVER_INITIATED) != 0; }

// Does a server activation of this grant concern a remote owner?
bool mirrored_on_owner(const Actor& a, const Grant& g)
{
    const int32_t policy = net_exec_policy(g);
    return a.owner_peer != 0 && (policy == kNetPredicted || policy == kNetServerInitiated);
}

ages_ab_net_msg message(int32_t kind, const Actor& a, uint64_t grant_net_id, const ages_ab_pkey& key)
{
    ages_ab_net_msg m = {};
    m.kind = kind;
    m.actor_net_id = a.net_id;
    m.grant_net_id = grant_net_id;
    m.pkey = key;
    return m;
}

Actor* actor_by_net_id(World& w, uint64_t net_id)
{
    if (!net_id) return nullptr;
    for (uint32_t d = 0; d < w.actor_ids.size(); ++d) {
        const uint32_t i = w.actor_ids.index_at(d);
        Actor* a = i < w.actors.size() ? w.actors[i] : nullptr;
        if (a && a->net_id == net_id) return a;
    }
    return nullptr;
}

Activation* find_activation(Actor& a, uint64_t grant, const ages_ab_pkey& key)
{
    for (Activation& act : a.activations)
        if (act.grant == grant && !(act.flags & AGES_AB_ACTIVATION_ENDING) && act.pkey.current == key.current &&
            is_server_key(act.pkey) == is_server_key(key))
            return &act;
    return nullptr;
}

void emit_prediction(World& w, Actor& a, uint64_t activation, int16_t key, bool caught_up)
{
    ages_ab_event e = make_event(a, AGES_AB_EV_PREDICTION);
    e.handle = activation;
    e.i0 = key;
    e.i1 = caught_up ? 1 : 0;
    emit(w, a, e);
}

void emit_rejected(World& w, Actor& a, uint64_t grant, uint64_t def)
{
    ages_ab_event e = make_event(a, AGES_AB_EV_ABILITY_FAILED);
    e.handle2 = grant;
    e.asset = def;
    e.i0 = AGES_AB_ACT_FAILED_REJECTED;
    e.tag = AGES_TAG_NONE;
    emit(w, a, e);
}

void remove_cue(World& w, Actor& a, uint32_t tag)
{
    if (!cue_remove(w, a, tag)) return;
    CueParams p = {};
    p.predicted = 1;
    cue_emit(w, a, kCueRemoved, tag, p);
}

void undo_side_effect(World& w, Actor& a, const NetRecord& r, bool refused)
{
    switch (r.kind) {
    case kJournalEffect: {
        const ActiveEffect* e = effect_from(w, r.handle);
        if (!e) break;
        if (e->flags & kEffectPredicted) effects_remove(w, r.handle, -1, false);
        // Predicted stacks on a server effect: on acceptance its own state wins.
        else if (refused && r.count > 0) effects_remove(w, r.handle, r.count, false);
        break;
    }
    case kJournalLooseTag:
        actor_tags_add(w, a, r.tag, -r.count, true);
        break;
    case kJournalCue:
        remove_cue(w, a, r.tag);
        break;
    default:
        break;
    }
}

// Take the records of `keys` out of the journal, oldest first.
void take_records(Journal& j, const Array<int16_t>& keys, Array<NetRecord>& out)
{
    uint32_t kept = 0;
    for (uint32_t i = 0; i < j.records.size(); ++i) {
        const NetRecord r = j.records[i];
        bool settled = false;
        for (int16_t k : keys) settled = settled || k == r.key;
        if (settled) out.push(r);
        else j.records[kept++] = r;
    }
    j.records.resize(kept);
}

void hold(World& w, const Array<NetRecord>& records, int32_t delta)
{
    for (uint32_t i = 0; i < records.size(); ++i) {
        bool seen = false;
        for (uint32_t k = 0; k < i && !seen; ++k) seen = records[k].actor == records[i].actor;
        if (seen) continue;
        if (Actor* a = actor_from(w, records[i].actor)) a->flush_hold += uint32_t(delta);
    }
}

void settle_records(World& w, const Array<NetRecord>& records)
{
    for (uint32_t i = 0; i < records.size(); ++i) {
        bool seen = false;
        for (uint32_t k = 0; k < i && !seen; ++k) seen = records[k].actor == records[i].actor;
        if (!seen) net_settle_actor(w, records[i].actor);
    }
}

// Caught up: drop the predicted copies, keep the activations.
void confirm_keys(World& w, Journal& j, const Array<int16_t>& keys)
{
    Array<NetRecord> records(w.ctx->host, AGES_MEM_TEMP);
    take_records(j, keys, records);
    hold(w, records, 1);
    for (const NetRecord& r : records) {
        Actor* a = actor_from(w, r.actor);
        if (!a) continue;
        if (r.kind != kJournalActivation) {
            undo_side_effect(w, *a, r, false);
            continue;
        }
        if (Activation* act = activation_find(w, r.handle, nullptr)) act->mode = kActModeConfirmed;
        emit_prediction(w, *a, r.handle, r.key, true);
        net_mark_dirty(w, *a);
    }
    hold(w, records, -1);
    settle_records(w, records);
}

// Rejected: undo newest first.
void reject_keys(World& w, Journal& j, const Array<int16_t>& keys)
{
    Array<NetRecord> records(w.ctx->host, AGES_MEM_TEMP);
    take_records(j, keys, records);
    hold(w, records, 1);
    for (uint32_t i = records.size(); i-- > 0;) {
        const NetRecord r = records[i];
        Actor* a = actor_from(w, r.actor);
        if (!a) continue;
        if (r.kind != kJournalActivation) {
            undo_side_effect(w, *a, r, true);
            continue;
        }
        Actor* owner = nullptr;
        const Activation* act = activation_find(w, r.handle, &owner);
        const uint64_t grant = act ? act->grant : 0;
        const Grant* g = act ? grant_find(w, grant, nullptr) : nullptr;
        const uint64_t def = g ? g->def->id : 0;
        if (act) {
            j.quiet_end = r.handle;
            abilities_end_one(w, r.handle, true);
            j.quiet_end = 0;
        }
        if (Actor* again = actor_from(w, r.actor)) {
            emit_rejected(w, *again, grant, def);
            emit_prediction(w, *again, r.handle, r.key, false);
        }
    }
    hold(w, records, -1);
    settle_records(w, records);
}

void ack_server_key(World& w, Journal& j, Actor& a, const ages_ab_pkey& key)
{
    if (ActorNet* n = net_actor(j, a.handle, true)) ack_put(n->ring, key);
    net_mark_dirty(w, a);
}

void refuse(World& w, const Actor& a, uint64_t grant_net_id, const ages_ab_pkey& key)
{
    net_send(w, message(AGES_AB_MSG_ACTIVATE_FAILED, a, grant_net_id, key));
}

ages_ab_gameplay_event trigger_of(const Actor& a, const ages_ab_net_msg& m)
{
    ages_ab_gameplay_event e = {};
    e.target.id = a.handle;
    e.instigator.id = a.handle;
    e.tag = m.tag;
    e.magnitude = m.f0;
    e.user = m.user;
    return e;
}

/* ---- server receive ------------------------------------------------------- */

void server_try_activate(World& w, Journal& j, Actor& a, const ages_ab_net_msg& m)
{
    Grant* g = net_find_grant(a, m.grant_net_id);
    if (!g) {
        refuse(w, a, m.grant_net_id, m.pkey);
        return;
    }
    const ActorNet* n = net_actor(j, a.handle, false);
    if (n && ack_has(n->ring, m.pkey.current)) {
        logf(*w.ctx, AGES_LOG_WARN, "net: replayed activation key %d ignored", int(m.pkey.current));
        return;
    }
    const int32_t policy = net_exec_policy(*g);
    if (!net_remote_may_activate(*g) || policy == kNetLocalOnly || (policy == kNetPredicted && !m.pkey.current)) {
        logf(*w.ctx, AGES_LOG_WARN, "net: client may not activate ability %llu; refused",
             static_cast<unsigned long long>(g->def->id));
        refuse(w, a, m.grant_net_id, m.pkey);
        return;
    }
    const uint64_t actor = a.handle;
    const ages_ab_gameplay_event trigger = trigger_of(a, m);
    ages_ab_activate_result result = {};
    abl_activate_local(w, a, *g, m.pkey, m.tag != AGES_TAG_NONE ? &trigger : nullptr, &result);
    if (Actor* again = actor_from(w, actor)) {
        // A key is acknowledged only when it was accepted: a refused one must
        // not catch up through replicated state that outruns the refusal.
        if (result.result == AGES_AB_ACT_OK) ack_server_key(w, j, *again, m.pkey);
        else refuse(w, *again, m.grant_net_id, m.pkey);
    }
}

void remote_end(World& w, Journal& j, Actor& a, const ages_ab_net_msg& m, bool cancelled)
{
    const Grant* g = net_find_grant(a, m.grant_net_id);
    if (!g) return;
    if (is_server(w) && !net_remote_may_terminate(*g, cancelled)) {
        logf(*w.ctx, AGES_LOG_WARN, "net: client may not %s ability %llu; ignored", cancelled ? "cancel" : "end",
             static_cast<unsigned long long>(g->def->id));
        return;
    }
    const uint64_t grant = g->handle;
    // Several activations can share a key only after a wrap; end the oldest.
    if (const Activation* act = find_activation(a, grant, m.pkey)) {
        j.quiet_end = act->handle;
        abilities_end_one(w, act->handle, cancelled);
        j.quiet_end = 0;
        return;
    }
    if (!is_client(w)) return;
    for (uint32_t i = 0; i < j.early.size(); ++i)
        if (j.early[i].grant_net_id == m.grant_net_id && j.early[i].pkey2.current == m.pkey.current) {
            j.early.remove_at(i);
            return;
        }
}

void remote_input(World& w, Actor& a, const ages_ab_net_msg& m, bool pressed)
{
    Grant* g = net_find_grant(a, m.grant_net_id);
    if (!g) return;
    g->input_pressed = pressed ? 1u : 0u;
    for (const Activation& act : a.activations) {
        if (act.grant != g->handle) continue;
        ages_ab_event e = make_event(a, AGES_AB_EV_INPUT);
        e.handle = act.handle;
        e.handle2 = g->handle;
        e.i0 = g->input_id;
        e.i1 = pressed ? 1 : 0;
        emit(w, a, e);
    }
}

void server_new_key(World& w, Journal& j, Actor& a, const ages_ab_net_msg& m)
{
    const int16_t base = m.pkey2.current;
    if (m.pkey.current <= 0 || base <= 0) return;
    bool accepted = false;
    for (Activation& act : a.activations)
        if (act.pkey.current == base && !is_server_key(act.pkey)) {
            act.pkey = m.pkey;
            accepted = true;
            break;
        }
    const ActorNet* n = net_actor(j, a.handle, false);
    accepted = accepted || (n && ack_has(n->ring, base));
    if (accepted) ack_server_key(w, j, a, m.pkey);
    else refuse(w, a, 0, m.pkey);
}

void generic(World& w, Journal& j, Actor& a, const ages_ab_net_msg& m)
{
    if (m.i0 == kGenericInputPressed || m.i0 == kGenericInputReleased) {
        remote_input(w, a, m, m.i0 == kGenericInputPressed);
    } else if (m.i0 == kGenericCancel) {
        remote_end(w, j, a, m, true);
    } else {
        ages_ab_event e = make_event(a, AGES_AB_EV_GAMEPLAY_EVENT);
        e.other.id = a.handle;
        e.tag = m.tag;
        e.f0 = m.f0;
        e.i0 = m.i0;
        e.user = m.user;
        emit(w, a, e);
    }
}

/* ---- client receive ------------------------------------------------------- */

void client_activate_ok(World& w, Journal& j, Actor& a, const ages_ab_net_msg& m)
{
    if (is_server_key(m.pkey2)) {
        Grant* g = net_find_grant(a, m.grant_net_id);
        if (!g) {
            if (j.early.size() < kMaxOutbox) j.early.push(m);
            return;
        }
        if (find_activation(a, g->handle, m.pkey2)) return;
        const ages_ab_gameplay_event trigger = trigger_of(a, m);
        abl_activate_remote(w, a, *g, m.pkey2, m.tag != AGES_TAG_NONE ? &trigger : nullptr);
        return;
    }
    // Confirmation of a predicted activation. The key itself is settled by the
    // replicated ack ring, together with the server's effects.
    for (const NetRecord& r : j.records)
        if (r.key == m.pkey.current && r.kind == kJournalActivation && r.actor == a.handle)
            if (Activation* act = activation_find(w, r.handle, nullptr)) act->mode = kActModeConfirmed;
}

// ClientTryActivateAbility. A request ahead of its grant waits like ACTIVATE_OK.
void client_try_activate(World& w, Journal& j, Actor& a, const ages_ab_net_msg& m)
{
    Grant* g = net_find_grant(a, m.grant_net_id);
    if (!g) {
        if (j.early.size() < kMaxOutbox) j.early.push(m);
        return;
    }
    const ages_ab_gameplay_event trigger = trigger_of(a, m);
    ages_ab_activate_result result = {};
    abl_client_try_activate(w, a, *g, m.tag != AGES_TAG_NONE ? &trigger : nullptr, &result);
}

void client_activate_failed(World& w, Actor& a, const ages_ab_net_msg& m)
{
    if (m.pkey.current > 0) {
        net_refuse_key(w, m.pkey.current);
        return;
    }
    const Grant* g = net_find_grant(a, m.grant_net_id);
    if (g) emit_rejected(w, a, g->handle, g->def->id);
}

void receive_one(World& w, Journal& j, uint64_t from_peer, const ages_ab_net_msg& m)
{
    Actor* a = actor_by_net_id(w, m.actor_net_id);
    if (!a) {
        logf(*w.ctx, AGES_LOG_INFO, "net: message %d for unknown actor %llu", int(m.kind),
             static_cast<unsigned long long>(m.actor_net_id));
        return;
    }
    if (m.pkey.current < 0 || m.pkey2.current < 0) return;
    const uint64_t actor = a->handle;
    if (is_server(w)) {
        if (!a->owner_peer || a->owner_peer != from_peer) {
            logf(*w.ctx, AGES_LOG_WARN, "net: peer %llu does not own actor %llu; message %d ignored",
                 static_cast<unsigned long long>(from_peer), static_cast<unsigned long long>(m.actor_net_id),
                 int(m.kind));
            return;
        }
        // Keys a client sends are its own, never server-initiated ones.
        const bool client_key = !is_server_key(m.pkey);
        switch (m.kind) {
        case AGES_AB_MSG_TRY_ACTIVATE:
            if (client_key) server_try_activate(w, j, *a, m);
            break;
        case AGES_AB_MSG_END: remote_end(w, j, *a, m, false); break;
        case AGES_AB_MSG_CANCEL: remote_end(w, j, *a, m, true); break;
        case AGES_AB_MSG_INPUT: remote_input(w, *a, m, m.i0 != 0); break;
        case AGES_AB_MSG_GENERIC: generic(w, j, *a, m); break;
        case AGES_AB_MSG_NEW_KEY:
            if (client_key) server_new_key(w, j, *a, m);
            break;
        default:
            logf(*w.ctx, AGES_LOG_WARN, "net: message %d is not valid from a client; ignored", int(m.kind));
            break;
        }
    } else {
        if (a->role != AGES_AB_ROLE_AUTONOMOUS) return;
        switch (m.kind) {
        case AGES_AB_MSG_ACTIVATE_FAILED: client_activate_failed(w, *a, m); break;
        case AGES_AB_MSG_ACTIVATE_OK: client_activate_ok(w, j, *a, m); break;
        case AGES_AB_MSG_CLIENT_TRY_ACTIVATE: client_try_activate(w, j, *a, m); break;
        case AGES_AB_MSG_END: remote_end(w, j, *a, m, false); break;
        case AGES_AB_MSG_CANCEL: remote_end(w, j, *a, m, true); break;
        case AGES_AB_MSG_GENERIC: generic(w, j, *a, m); break;
        case AGES_AB_MSG_KEY_ACK: net_ack_key(w, m.pkey.current); break;
        default:
            logf(*w.ctx, AGES_LOG_WARN, "net: message %d is not valid from the server; ignored", int(m.kind));
            break;
        }
    }
    net_settle_actor(w, actor);
}

/* ---- API ------------------------------------------------------------------ */

ages_result AGES_CALL outbox_get(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_net_msg** out_msgs,
                                 uint64_t* out_count)
{
    World* w = ctx ? world_from(ctx, world) : nullptr;
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (!out_msgs || !out_count) return AGES_ERR_INVALID_ARG;
    *out_msgs = w->net ? w->net->outbox.data() : nullptr;
    *out_count = w->net ? w->net->outbox.size() : 0;
    return AGES_OK;
}

ages_result AGES_CALL outbox_consume(ages_plugin_ctx* ctx, ages_ab_world world, uint64_t count)
{
    World* w = ctx ? world_from(ctx, world) : nullptr;
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (w->in_range) return AGES_ERR_STATE;
    if (!w->net) return count ? AGES_ERR_INVALID_ARG : AGES_OK;
    Array<ages_ab_net_msg>& box = w->net->outbox;
    if (count > box.size()) return AGES_ERR_INVALID_ARG;
    const uint32_t left = box.size() - uint32_t(count);
    if (count && left) memmove(box.data(), box.data() + count, left * sizeof(ages_ab_net_msg));
    box.resize(left);
    return AGES_OK;
}

ages_result AGES_CALL receive(ages_plugin_ctx* ctx, ages_ab_world world, uint64_t from_peer,
                              const ages_ab_net_msg* msgs, uint32_t count)
{
    World* w = ctx ? world_from(ctx, world) : nullptr;
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (w->in_range) return AGES_ERR_STATE;
    if (count && !msgs) return AGES_ERR_INVALID_ARG;
    if (!is_client(*w) && !is_server(*w)) return AGES_ERR_STATE;
    Journal* j = net_get(*w);
    if (!j) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < count; ++i) receive_one(*w, *j, from_peer, msgs[i]);
    return AGES_OK;
}

ages_result AGES_CALL key_new(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_activation id, ages_ab_pkey* out)
{
    World* w = ctx ? world_from(ctx, world) : nullptr;
    if (!w || !out) return AGES_ERR_INVALID_ARG;
    if (w->in_range) return AGES_ERR_STATE;
    *out = {};
    if (!is_client(*w)) return AGES_ERR_STATE;
    Actor* a = nullptr;
    Activation* act = activation_find(*w, id.id, &a);
    if (!act) return AGES_ERR_INVALID_HANDLE;
    const Grant* g = grant_find(*w, act->grant, nullptr);
    if (!g || a->role != AGES_AB_ROLE_AUTONOMOUS || !act->pkey.current || is_server_key(act->pkey))
        return AGES_ERR_STATE;
    Journal* j = net_get(*w);
    if (!j) return AGES_ERR_OUT_OF_MEMORY;
    const ages_ab_pkey base = act->pkey;
    const ages_ab_pkey key = key_make_dependent(j->gen, j->pending, base);
    if (!key.current) return AGES_ERR_OUT_OF_MEMORY;
    act->pkey = key;
    ages_ab_net_msg m = message(AGES_AB_MSG_NEW_KEY, *a, net_grant_id(*g), key);
    m.pkey2 = base;
    net_send(*w, m);
    *out = key;
    return AGES_OK;
}

}  // namespace

/* ---- shared with net_state.cpp -------------------------------------------- */

Journal* net_get(World& w)
{
    if (!w.net) w.net = w.ctx->host.create<Journal>(w.ctx->host);
    return w.net;
}

ActorNet* net_actor(Journal& j, uint64_t actor, bool create)
{
    for (ActorNet& n : j.actors)
        if (n.actor == actor) return &n;
    if (!create) return nullptr;
    ActorNet n = {};
    n.actor = actor;
    return j.actors.push(n) ? &j.actors.back() : nullptr;
}

uint64_t net_stamp(const World& w) { return (uint64_t(w.frame_seq) << 32) | (w.net ? w.net->counter : 0u); }

Grant* net_find_grant(Actor& a, uint64_t grant_net_id)
{
    if (!grant_net_id) return nullptr;
    for (Grant& g : a.grants)
        if (net_grant_id(g) == grant_net_id) return &g;
    return nullptr;
}

bool net_ask_client(World& w, Actor& a, const Grant& g, const ages_ab_gameplay_event* trigger)
{
    Journal* j = net_get(w);
    if (!j || !is_server(w) || !a.net_id || !a.owner_peer || j->outbox.size() >= kMaxOutbox) return false;
    ages_ab_net_msg m = message(AGES_AB_MSG_CLIENT_TRY_ACTIVATE, a, net_grant_id(g), ages_ab_pkey{});
    if (trigger) {
        m.tag = trigger->tag;
        m.f0 = trigger->magnitude;
        m.user = trigger->user;
    }
    return j->outbox.push(m);
}

void net_send(World& w, const ages_ab_net_msg& m)
{
    Journal* j = net_get(w);
    if (!j) return;
    if (j->outbox.size() >= kMaxOutbox || !j->outbox.push(m))
        logf(*w.ctx, AGES_LOG_ERROR, "net: outbox full, message %d dropped", int(m.kind));
}

void net_ack_key(World& w, int16_t key)
{
    Journal* j = w.net;
    if (!j || key <= 0 || !key_is_pending(j->pending, key)) return;
    Array<int16_t> keys(w.ctx->host, AGES_MEM_TEMP);
    key_catch_up(j->pending, key, keys);
    // Keys too old to be acknowledged now count as caught up.
    Array<int16_t> stale(w.ctx->host, AGES_MEM_TEMP);
    key_stale(j->pending, key, stale);
    for (int16_t k : stale) {
        key_drop(j->pending, k);
        keys.push(k);
    }
    confirm_keys(w, *j, keys);
}

void net_refuse_key(World& w, int16_t key)
{
    Journal* j = w.net;
    if (!j) return;
    Array<int16_t> keys(w.ctx->host, AGES_MEM_TEMP);
    key_reject(j->pending, key, keys);
    if (keys.size()) reject_keys(w, *j, keys);
}

void net_flush_early(World& w)
{
    Journal* j = w.net;
    if (!j || !j->early.size()) return;
    Array<ages_ab_net_msg> waiting(w.ctx->host, AGES_MEM_TEMP);
    waiting.swap(j->early);
    for (const ages_ab_net_msg& m : waiting)
        if (Actor* a = actor_by_net_id(w, m.actor_net_id)) {
            const uint64_t actor = a->handle;
            if (m.kind == AGES_AB_MSG_CLIENT_TRY_ACTIVATE) client_try_activate(w, *j, *a, m);
            else client_activate_ok(w, *j, *a, m);
            net_settle_actor(w, actor);
        }
}

void net_settle_actor(World& w, uint64_t actor)
{
    Actor* a = actor_from(w, actor);
    if (a) actor_tags_process(w, *a);
    if ((a = actor_from(w, actor)) != nullptr) attr_flush(w, *a, 0);
    run_queue(w);
}

void net_forget_actor(Journal& j, uint64_t actor)
{
    for (uint32_t i = j.records.size(); i-- > 0;)
        if (j.records[i].actor == actor) j.records.remove_at(i);
    for (uint32_t i = j.actors.size(); i-- > 0;)
        if (j.actors[i].actor == actor) j.actors.remove_at(i);
    for (uint32_t i = j.effects.size(); i-- > 0;)
        if (j.effects[i].actor == actor) j.effects.remove_at(i);
    for (uint32_t i = j.counts.size(); i-- > 0;)
        if (j.counts[i].actor == actor) j.counts.remove_at(i);
}

/* ---- hooks ---------------------------------------------------------------- */

bool net_key_predictive(const World& w, const ages_ab_pkey& key)
{
    return is_client(w) && w.net && key.current > 0 && !is_server_key(key) && key_is_pending(w.net->pending, key.current);
}

void net_journal_record(World& w, ages_ab_pkey pkey, const JournalEntry& entry)
{
    if (is_server(w)) {
        // The server journals nothing; it announces activations to the owner.
        if (entry.kind != kJournalActivation) return;
        Actor* a = nullptr;
        Activation* act = activation_find(w, entry.handle, &a);
        const Grant* g = act ? grant_find(w, act->grant, nullptr) : nullptr;
        if (!g || !mirrored_on_owner(*a, *g)) return;
        ages_ab_net_msg m = message(AGES_AB_MSG_ACTIVATE_OK, *a, net_grant_id(*g), pkey);
        if (!pkey.current) {
            Journal* j = net_get(w);
            if (!j) return;
            act->pkey = key_make_server(j->server_gen);
            m.pkey2 = act->pkey;
            m.tag = act->trigger.tag;
            m.f0 = act->trigger.magnitude;
            m.user = act->trigger.user;
        }
        net_send(w, m);
        return;
    }
    if (!net_key_predictive(w, pkey)) return;
    const NetRecord r = {pkey.current, int16_t(entry.kind), entry.count, entry.actor, entry.handle, entry.tag, 0};
    if (!w.net->records.push(r)) logf(*w.ctx, AGES_LOG_ERROR, "net: journal out of memory");
}

void net_mark_dirty(World& w, Actor& a)
{
    if (!is_server(w) && !is_client(w)) return;
    // A RANGE job only writes its own actor; the world stamp is read-only there.
    if (w.in_range) {
        a.net_seq = net_stamp(w) + 1;
        return;
    }
    if (Journal* j = net_get(w)) j->counter += 2;
    a.net_seq = net_stamp(w);
}

void net_try_activate(World& w, Actor& a, Grant& g, int32_t policy, const ages_ab_gameplay_event* trigger,
                      ages_ab_activate_result* out)
{
    *out = {};
    Journal* j = net_get(w);
    if (!j || !a.net_id) {
        out->result = AGES_AB_ACT_FAILED_NET_POLICY;
        return;
    }
    ages_ab_pkey key = {};
    if (policy == kNetPredicted) {
        key = key_make(j->gen, j->pending);
        if (!key.current) {
            out->result = AGES_AB_ACT_FAILED_INVALID;
            return;
        }
    }
    ages_ab_net_msg m = message(AGES_AB_MSG_TRY_ACTIVATE, a, net_grant_id(g), key);
    if (trigger) {
        m.tag = trigger->tag;
        m.f0 = trigger->magnitude;
        m.user = trigger->user;
    }
    // Queued first: the activation may end, and report that, at once.
    const uint32_t at = j->outbox.size();
    net_send(w, m);
    if (policy != kNetPredicted) {
        out->result = AGES_AB_ACT_PENDING_SERVER;
        return;
    }
    abl_activate_local(w, a, g, key, trigger, out);
    if (out->result != AGES_AB_ACT_OK) {
        if (at < j->outbox.size()) j->outbox.remove_at(at);
        Array<int16_t> keys(w.ctx->host, AGES_MEM_TEMP);
        key_reject(j->pending, key.current, keys);
        if (keys.size()) reject_keys(w, *j, keys);
        return;
    }
    out->pkey = key;
}

void net_on_end_or_cancel(World& w, Actor& a, Activation& act, bool cancelled)
{
    if (w.net && w.net->quiet_end == act.handle) return;
    const Grant* g = grant_find(w, act.grant, nullptr);
    if (!g || !act.pkey.current || !a.net_id) return;
    if (is_server(w) ? !mirrored_on_owner(a, *g)
                     : !(is_client(w) && a.role == AGES_AB_ROLE_AUTONOMOUS && net_client_reports_end(*g)))
        return;
    net_send(w, message(cancelled ? AGES_AB_MSG_CANCEL : AGES_AB_MSG_END, a, net_grant_id(*g), act.pkey));
}

void net_on_input(World& w, Actor& a, const Grant& g, bool pressed)
{
    if (!is_client(w) || a.role != AGES_AB_ROLE_AUTONOMOUS || !a.net_id || g.active_count <= 0) return;
    if (net_exec_policy(g) == kNetLocalOnly) return;
    for (const Activation& act : a.activations) {
        if (act.grant != g.handle) continue;
        ages_ab_net_msg m = message(AGES_AB_MSG_INPUT, a, net_grant_id(g), act.pkey);
        m.i0 = pressed ? 1 : 0;
        net_send(w, m);
        return;
    }
}

void net_run_deferred(World&, Actor&, const DeferredItem&) {}

void net_world_destroy(World& w)
{
    w.ctx->host.destroy(w.net);
    w.net = nullptr;
}

void net_api_fill(ages_ability_api& api)
{
    api.net_outbox_get = outbox_get;
    api.net_outbox_consume = outbox_consume;
    api.net_receive = receive;
    api.net_dirty_actors = net_dirty_actors_api;
    api.net_write_actor = net_write_actor_api;
    api.net_read_actor = net_read_actor_api;
    api.prediction_key_new = key_new;
}

}  // namespace ab
}  // namespace ages
