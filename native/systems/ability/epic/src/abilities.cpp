// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/
//           Private/AbilitySystemComponent_Abilities.cpp (GiveAbility, GiveAbilityAndActivateOnce,
//           ClearAbility, SetRemoveAbilityOnEnd, TryActivateAbility, InternalTryActivateAbility,
//           NotifyAbilityEnded, CancelAbilities, HandleGameplayEvent, TriggerAbilityFromGameplayEvent,
//           MonitoredTagChanged, HasNetworkAuthorityToActivateTriggeredAbility,
//           AbilityLocalInputPressed/Released, GetActivatableGameplayAbilitySpecsByAllMatchingTags),
//           Private/Abilities/GameplayAbility.cpp (PreActivate, EndAbility, CancelAbility),
//           Private/GameplayEffectComponents/AbilitiesGameplayEffectComponent.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
#include "ability_rules.hpp"

#include "iface_abilities.hpp"
#include "iface_effects.hpp"
#include "iface_net.hpp"
#include "runtime.hpp"

namespace ages {
namespace ab {

namespace {

bool is_client(const World& w) { return w.desc.net_mode == AGES_AB_NET_CLIENT; }

// "Locally controlled": here on a client, or an actor no remote peer drives.
bool is_local(const World& w, const Actor& a)
{
    return is_client(w) ? a.role == AGES_AB_ROLE_AUTONOMOUS : a.owner_peer == 0;
}

// HasNetworkAuthorityToActivateTriggeredAbility.
bool may_trigger(const World& w, const Actor& a, const Grant& g)
{
    const int32_t policy = ability_def(g.def)->net_execution;
    if (policy == AGES_AB_NETEXEC_LOCAL_ONLY || policy == AGES_AB_NETEXEC_LOCAL_PREDICTED) return is_local(w, a);
    return !is_client(w);
}

bool tag_event_trigger(const ages_ab_trigger& t) { return t.source != AGES_AB_TRIGGER_GAMEPLAY_EVENT; }

void failed(World& w, Actor& a, const Grant& g, int32_t code, uint32_t fail_tag)
{
    ages_ab_event e = make_event(a, AGES_AB_EV_ABILITY_FAILED);
    e.handle2 = g.handle;
    e.asset = g.def->id;
    e.i0 = code;
    e.tag = fail_tag;
    emit(w, a, e);
}

Array<uint64_t>& copy_handles(Array<uint64_t>& out, const Array<Grant>& grants)
{
    for (const Grant& g : grants) out.push(g.handle);
    return out;
}

void activations_of(const Actor& a, uint64_t grant, Array<uint64_t>& out)
{
    for (const Activation& act : a.activations)
        if (act.grant == grant && !(act.flags & AGES_AB_ACTIVATION_ENDING)) out.push(act.handle);
}

void unlock(World& w, uint64_t grant)
{
    Grant* g = grant_find(w, grant, nullptr);
    if (!g || !g->lock) return;
    if (--g->lock) return;
    if ((g->flags & kGrantClearPending) || ((g->flags & AGES_AB_GRANT_PENDING_REMOVE) && g->active_count <= 0))
        abilities_clear(w, grant, false);
}

// ApplyGameplayEffectSpecToTarget for the definition's built-in effects.
void apply_activation_effects(World& w, uint64_t activation)
{
    Actor* a = nullptr;
    Activation* act = activation_find(w, activation, &a);
    if (!act) return;
    const Grant* g = grant_find(w, act->grant, nullptr);
    if (!g) return;
    const ages_ab_ability_def* d = ability_def(g->def);
    const ages_ab_ability_effect* effects = def_span<ages_ab_ability_effect>(d, d->on_activate_effects);
    const uint32_t count = d->on_activate_effects.count;
    if (!count) return;
    const ages_ab_gameplay_event trigger = act->trigger;
    const ages_ab_pkey pkey = act->pkey;
    const bool has_trigger = trigger.tag != AGES_TAG_NONE;
    const Grant grant = *g;  // applying an effect can move the grant
    const Actor& owner = *a;
    for (uint32_t i = 0; i < count; ++i) {
        ages_ab_effect_spec spec = ability_effect_spec(owner, grant, effects[i].effect, activation);
        spec.pkey = pkey;
        if (effects[i].target == AGES_AB_TARGET_EVENT_TARGET) {
            if (has_trigger && trigger.target.id) spec.target = trigger.target;
        } else if (effects[i].target == AGES_AB_TARGET_EVENT_INSTIGATOR) {
            if (!has_trigger || !trigger.instigator.id) continue;
            spec.target = trigger.instigator;
        }
        effects_apply(w, spec);
    }
}

// PreActivate, then the built-in behaviour that stands in for ActivateAbility.
// A mirror of a server activation stops after PreActivate: the server commits,
// applies the effects and ends it.
uint64_t activate(World& w, Actor& a, uint64_t grant, const ages_ab_gameplay_event* trigger, ages_ab_pkey pkey,
                  int32_t mode, bool mirror = false)
{
    Grant* g = grant_find(w, grant, nullptr);
    if (!g) return 0;
    const Asset* asset = g->def;
    const ages_ab_ability_def* d = ability_def(asset);
    const tags::Span owned = def_tags(d, d->activation_owned_tags);
    const tags::Span blocks = def_tags(d, d->block_abilities_with_tags);
    const tags::Span cancels = def_tags(d, d->cancel_abilities_with_tags);

    Activation proto = {};
    proto.grant = grant;
    proto.pkey = pkey;
    proto.mode = mode;
    proto.start_time = ability_now(w);
    proto.auto_end_time = -1.0;
    if (trigger) proto.trigger = *trigger;
    if (owned.count + blocks.count) {
        // What was added is remembered, so ending undoes exactly it even after a relink.
        proto.tags = w.ctx->host.alloc<uint32_t>(uint64_t(owned.count) + blocks.count, AGES_MEM_STATE);
        if (!proto.tags) return 0;
        if (owned.count) memcpy(proto.tags, owned.ids, owned.count * sizeof(uint32_t));
        if (blocks.count) memcpy(proto.tags + owned.count, blocks.ids, blocks.count * sizeof(uint32_t));
        proto.owned_count = owned.count;
        proto.blocked_count = blocks.count;
    }
    const uint64_t activation = activation_insert(w, a, proto);
    if (!activation) return 0;
    // Every activation, keyed or not; networking filters. A rejected prediction
    // ends the activation, which also takes back its owned tags and blocks.
    if (!mirror) net_journal_record(w, pkey, JournalEntry{kJournalActivation, 1, a.handle, activation, 0, 0});

    for (uint32_t i = 0; i < owned.count; ++i) actor_tags_add(w, a, owned.ids[i], 1, true);

    ages_ab_event e = make_event(a, AGES_AB_EV_ABILITY_ACTIVATED);
    e.handle = activation;
    e.handle2 = grant;
    e.asset = asset->id;
    e.i0 = mode;
    if (trigger) {
        e.tag = trigger->tag;
        e.f0 = trigger->magnitude;
        e.other = trigger->instigator;
    }
    emit(w, a, e);

    for (uint32_t i = 0; i < blocks.count; ++i) actor_blocked_add(w, a, blocks.ids[i], 1, true);
    if (cancels.count) abilities_cancel_matching(w, a.handle, cancels, tags::Span{}, activation);

    // Counted after block and cancel, so an ability cannot cancel itself.
    g = grant_find(w, grant, nullptr);
    if (g) ++g->active_count;
    actor_tags_process(w, a);
    if (mirror) return activation;

    if (d->flags & AGES_AB_ABL_AUTO_COMMIT) {
        const int32_t committed = abilities_commit_one(w, activation, AGES_AB_COMMIT_ALL);
        if (committed != AGES_AB_ACT_OK) {
            abilities_end_one(w, activation, true);
            return activation;
        }
    }
    if (!activation_find(w, activation, nullptr)) return activation;
    apply_activation_effects(w, activation);

    if (d->flags & AGES_AB_ABL_AUTO_END) {
        Activation* act = activation_find(w, activation, nullptr);
        if (!act) return activation;
        if (!(d->auto_end_delay > 0.0f)) {
            abilities_end_one(w, activation, false);
        } else {
            act->auto_end_time = ability_now(w) + double(d->auto_end_delay);
            if (act->auto_end_time < a.next_due) a.next_due = act->auto_end_time;
        }
    }
    return activation;
}

// InternalTryActivateAbility. The grant exists and the actor is not a proxy.
void internal_try(World& w, Actor& a, uint64_t grant, const ages_ab_gameplay_event* trigger, ages_ab_pkey pkey,
                  int32_t mode, ages_ab_activate_result* out)
{
    *out = {};
    Grant* g = grant_find(w, grant, nullptr);
    if (!g) {
        out->result = AGES_AB_ACT_FAILED_INVALID;
        return;
    }
    const ages_ab_ability_def* d = ability_def(g->def);

    uint32_t fail = AGES_TAG_NONE;
    const int32_t can = ability_can_activate(w, a, *g, trigger ? &trigger->instigator_tags : nullptr,
                                             trigger ? &trigger->target_tags : nullptr, &fail);
    if (can != AGES_AB_ACT_OK) {
        out->result = can;
        out->fail_tag = fail;
        failed(w, a, *g, can, fail);
        return;
    }

    ++g->lock;
    if (d->instancing == AGES_AB_INSTANCE_PER_ACTOR && g->active_count > 0) {
        if (!(d->flags & AGES_AB_ABL_RETRIGGER)) {
            out->result = AGES_AB_ACT_FAILED_ACTIVE;
            unlock(w, grant);
            return;
        }
        Array<uint64_t> live(w.ctx->host, AGES_MEM_TEMP);
        activations_of(a, grant, live);
        for (uint64_t h : live) abilities_end_one(w, h, false);
    }

    const uint64_t activation = activate(w, a, grant, trigger, pkey, mode);
    if (activation) {
        out->activation.id = activation;
        out->activated_count = 1;
        out->pkey = pkey;
        out->result = AGES_AB_ACT_OK;
    } else {
        out->result = AGES_AB_ACT_FAILED_INVALID;
    }
    unlock(w, grant);
}

// TryActivateAbility: the gates in front of InternalTryActivateAbility.
void try_grant(World& w, Actor& a, uint64_t grant, const ages_ab_gameplay_event* trigger, uint32_t req_flags,
               ages_ab_activate_result* out)
{
    *out = {};
    Grant* g = grant_find(w, grant, nullptr);
    if (!g || (g->flags & (AGES_AB_GRANT_PENDING_REMOVE | kGrantClearPending))) {
        out->result = AGES_AB_ACT_FAILED_INVALID;
        return;
    }
    if (a.role == AGES_AB_ROLE_SIMULATED) {
        out->result = AGES_AB_ACT_FAILED_NET_POLICY;
        return;
    }
    const int32_t policy = ability_def(g->def)->net_execution;
    const bool local_policy =
        policy == AGES_AB_NETEXEC_LOCAL_ONLY || policy == AGES_AB_NETEXEC_LOCAL_PREDICTED;
    if (!is_local(w, a) && local_policy) {
        // The original asks the owning client to run it (ClientTryActivateAbility).
        if (!is_client(w) && !(req_flags & AGES_AB_ACTIVATE_NO_REMOTE) && net_ask_client(w, a, *g, trigger)) {
            out->result = AGES_AB_ACT_PENDING_CLIENT;
            return;
        }
        out->result = AGES_AB_ACT_FAILED_NET_POLICY;
        failed(w, a, *g, out->result, AGES_TAG_NONE);
        return;
    }
    if (is_client(w) && policy != AGES_AB_NETEXEC_LOCAL_ONLY) {
        if (req_flags & AGES_AB_ACTIVATE_NO_REMOTE) {
            if (policy == AGES_AB_NETEXEC_LOCAL_PREDICTED) {
                internal_try(w, a, grant, trigger, ages_ab_pkey{}, AGES_AB_ACTMODE_PREDICTING, out);
            } else {
                out->result = AGES_AB_ACT_FAILED_NET_POLICY;
                failed(w, a, *g, out->result, AGES_TAG_NONE);
            }
            return;
        }
        // The original checks here before asking the server to run it.
        if (policy == AGES_AB_NETEXEC_SERVER_INITIATED || policy == AGES_AB_NETEXEC_SERVER_ONLY) {
            uint32_t fail = AGES_TAG_NONE;
            const int32_t can = ability_can_activate(w, a, *g, nullptr, nullptr, &fail);
            if (can != AGES_AB_ACT_OK) {
                out->result = can;
                out->fail_tag = fail;
                failed(w, a, *g, can, fail);
                return;
            }
        }
        net_try_activate(w, a, *g, policy, trigger, out);
        return;
    }
    internal_try(w, a, grant, trigger, ages_ab_pkey{},
                 is_client(w) ? AGES_AB_ACTMODE_NON_AUTHORITY : AGES_AB_ACTMODE_AUTHORITY, out);
}

bool actor_has_grant_from(const World& w, const Actor& a, uint64_t effect, uint64_t def)
{
    (void)w;
    for (const Grant& g : a.grants)
        if ((g.flags & kGrantFromEffect) && g.granted_by_effect == effect && g.def->id == def) return true;
    return false;
}

void run_tag_trigger(World& w, Actor& a, uint32_t tag, int32_t new_count)
{
    Array<uint64_t> grants(w.ctx->host, AGES_MEM_TEMP);
    copy_handles(grants, a.grants);
    for (uint64_t h : grants) {
        const Grant* g = grant_find(w, h, nullptr);
        if (!g || !may_trigger(w, a, *g)) continue;
        const ages_ab_ability_def* d = ability_def(g->def);
        const ages_ab_trigger* triggers = def_span<ages_ab_trigger>(d, d->triggers);
        for (uint32_t i = 0; i < d->triggers.count; ++i) {
            if (triggers[i].tag != tag || !tag_event_trigger(triggers[i])) continue;
            if (new_count > 0) {
                ages_ab_gameplay_event data = {};
                data.tag = tag;
                data.magnitude = float(new_count);
                data.instigator.id = a.handle;
                data.target.id = a.handle;
                ages_ab_activate_result result;
                internal_try(w, a, h, &data, ages_ab_pkey{}, AGES_AB_ACTMODE_AUTHORITY, &result);
            } else if (triggers[i].source == AGES_AB_TRIGGER_OWNED_TAG_PRESENT) {
                Array<uint64_t> live(w.ctx->host, AGES_MEM_TEMP);
                activations_of(a, h, live);
                for (uint64_t act : live) abilities_end_one(w, act, true);
            }
        }
    }
}

}  // namespace

/* ---- grants ---------------------------------------------------------------- */

uint64_t abilities_give(World& w, Actor& a, const GiveParams& p, bool defer_activation)
{
    if (!p.def || is_client(w)) return 0;
    const ages_ab_ability_def* d = ability_def(p.def);
    const bool once = (p.flags & AGES_AB_GRANT_ACTIVATE_ONCE) != 0;
    // An ability that never runs on the server cannot be activated from there.
    if (once && d->net_execution == AGES_AB_NETEXEC_LOCAL_ONLY) return 0;

    Grant proto = {};
    proto.def = p.def;
    proto.source_object = p.source_object;
    proto.granted_by_effect = p.granted_by_effect;
    proto.removal_policy = p.removal_policy;
    proto.level = p.level;
    proto.input_id = p.input_id;
    proto.dynamic_tags = p.dynamic_tags;
    proto.flags = (once ? AGES_AB_GRANT_ACTIVATE_ONCE | AGES_AB_GRANT_PENDING_REMOVE : 0u) |
                  (p.granted_by_effect ? kGrantFromEffect : 0u);
    const uint64_t grant = grant_insert(w, a, proto);
    if (!grant) return 0;

    ages_ab_event e = make_event(a, AGES_AB_EV_ABILITY_GRANTED);
    e.handle = grant;
    e.asset = p.def->id;
    emit(w, a, e);

    if (!once && !(d->flags & AGES_AB_ABL_ACTIVATE_ON_GRANTED)) return grant;
    if (defer_activation) {
        DeferredItem item = {};
        item.kind = kDeferPassive;
        item.actor = a.handle;
        item.a = grant;
        defer(w, a, item);
        return grant;
    }
    ++grant_find(w, grant, nullptr)->lock;
    ages_ab_activate_result result;
    internal_try(w, a, grant, nullptr, ages_ab_pkey{}, AGES_AB_ACTMODE_AUTHORITY, &result);
    // A failed or already finished activate-once grant goes away here.
    unlock(w, grant);
    if (once && !grant_find(w, grant, nullptr) && result.result != AGES_AB_ACT_OK) return 0;
    return grant;
}

void abilities_clear(World& w, uint64_t grant, bool remove_on_end)
{
    Actor* a = nullptr;
    Grant* g = grant_find(w, grant, &a);
    if (!g) return;
    if (remove_on_end && g->active_count > 0) {
        g->flags |= AGES_AB_GRANT_PENDING_REMOVE;
        return;
    }
    if (g->lock) {
        g->flags |= kGrantClearPending;
        return;
    }
    ++g->lock;
    g->flags |= kGrantClearPending;
    Array<uint64_t> live(w.ctx->host, AGES_MEM_TEMP);
    activations_of(*a, grant, live);
    for (uint64_t h : live) abilities_end_one(w, h, true);

    g = grant_find(w, grant, &a);
    if (!g) return;
    if ((g->flags & kGrantFromEffect)) {
        ActiveEffect* effect = effect_from(w, g->granted_by_effect);
        for (uint32_t i = 0; effect && i < effect->grants.size(); ++i)
            if (effect->grants[i] == grant) {
                effect->grants.remove_at(i);
                break;
            }
    }
    ages_ab_event e = make_event(*a, AGES_AB_EV_ABILITY_REMOVED);
    e.handle = grant;
    e.asset = g->def->id;
    grant_erase(w, *a, grant);
    emit(w, *a, e);
}

/* ---- activation ------------------------------------------------------------ */

void abilities_try(World& w, const ages_ab_activate_req& req, ages_ab_activate_result* out)
{
    *out = {};
    out->result = AGES_AB_ACT_FAILED_INVALID;
    Actor* a = actor_from(w, req.actor.id);

    if (req.mode == AGES_AB_ACTIVATE_BY_GRANT) {
        Actor* owner = nullptr;
        if (!grant_find(w, req.grant.id, &owner) || (req.actor.id && owner != a)) return;
        try_grant(w, *owner, req.grant.id, nullptr, req.flags, out);
        return;
    }
    if (!a) return;
    if (req.mode == AGES_AB_ACTIVATE_BY_DEF) {
        for (const Grant& g : a->grants)
            if (g.def->id == req.def) {
                try_grant(w, *a, g.handle, nullptr, req.flags, out);
                return;
            }
        return;
    }
    if (req.mode != AGES_AB_ACTIVATE_BY_TAGS || !req.tags.count) return;

    // Every grant whose tags have all of these and whose tag requirements pass
    // right now; the list is fixed before the first one runs.
    Array<uint64_t> matches(w.ctx->host, AGES_MEM_TEMP);
    uint32_t refused_tag = AGES_TAG_NONE;
    bool refused = false;
    for (const Grant& g : a->grants) {
        bool all = true;
        for (uint32_t i = 0; i < req.tags.count && i < AGES_TAG_SET_MAX && all; ++i) {
            const uint32_t wanted = req.tags.ids[i];
            const tags::Span one{&wanted, 1};
            all = ability_tags_match_any(w, g, one);
        }
        if (!all) continue;
        uint32_t fail = AGES_TAG_NONE;
        if (ability_tags_satisfied(w, *a, g, nullptr, nullptr, &fail)) {
            matches.push(g.handle);
        } else if (!refused) {
            refused = true;
            refused_tag = fail;
        }
    }
    if (!matches.size() && refused) {
        out->result = AGES_AB_ACT_FAILED_TAGS;
        out->fail_tag = refused_tag;
        return;
    }
    bool first_failure = true;
    uint32_t started = 0;
    for (uint64_t h : matches) {
        ages_ab_activate_result one;
        try_grant(w, *a, h, nullptr, req.flags, &one);
        if (one.result >= 0) {
            if (!started && out->result < 0) *out = one;
            started += one.activated_count;
        } else if (first_failure && !started) {
            *out = one;
            first_failure = false;
        }
    }
    out->activated_count = started;
}

void abl_activate_local(World& w, Actor& a, Grant& grant, ages_ab_pkey pkey, const ages_ab_gameplay_event* trigger,
                        ages_ab_activate_result* out)
{
    const int32_t mode = !is_client(w)      ? AGES_AB_ACTMODE_AUTHORITY
                         : pkey.current     ? AGES_AB_ACTMODE_PREDICTING
                                            : AGES_AB_ACTMODE_NON_AUTHORITY;
    internal_try(w, a, grant.handle, trigger, pkey, mode, out);
}

void abl_client_try_activate(World& w, Actor& a, Grant& grant, const ages_ab_gameplay_event* trigger,
                             ages_ab_activate_result* out)
{
    try_grant(w, a, grant.handle, trigger, 0, out);
}

uint64_t abl_activate_remote(World& w, Actor& a, Grant& grant, ages_ab_pkey pkey, const ages_ab_gameplay_event* trigger)
{
    return activate(w, a, grant.handle, trigger, pkey, AGES_AB_ACTMODE_NON_AUTHORITY, true);
}

bool abilities_end_one(World& w, uint64_t activation, bool cancelled)
{
    Actor* a = nullptr;
    Activation* act = activation_find(w, activation, &a);
    if (!act || (act->flags & AGES_AB_ACTIVATION_ENDING)) return false;
    act->flags |= AGES_AB_ACTIVATION_ENDING;
    const uint64_t grant = act->grant;
    net_on_end_or_cancel(w, *a, *act, cancelled);

    // Remove the tags this activation added, then its blocks. The hook above may
    // have moved the record.
    act = activation_find(w, activation, &a);
    if (!act) return false;
    const uint32_t* tags = act->tags;
    const uint32_t owned = act->owned_count, blocked = act->blocked_count;
    for (uint32_t i = 0; i < owned; ++i) actor_tags_add(w, *a, tags[i], -1, true);
    for (uint32_t i = 0; i < blocked; ++i) actor_blocked_add(w, *a, tags[owned + i], -1, true);
    activation_erase(w, *a, activation);

    Grant* g = grant_find(w, grant, nullptr);
    if (g && g->active_count > 0) --g->active_count;

    ages_ab_event e = make_event(*a, AGES_AB_EV_ABILITY_ENDED);
    e.handle = activation;
    e.handle2 = grant;
    e.asset = g ? g->def->id : 0;
    e.i0 = cancelled ? 1 : 0;
    emit(w, *a, e);
    actor_tags_process(w, *a);

    g = grant_find(w, grant, nullptr);
    if (g && !g->lock && (g->flags & AGES_AB_GRANT_PENDING_REMOVE) && g->active_count <= 0)
        abilities_clear(w, grant, false);
    return true;
}

void abilities_cancel_matching(World& w, uint64_t actor, tags::Span with, tags::Span without, uint64_t ignore)
{
    Actor* a = actor_from(w, actor);
    if (!a || !a->activations.size()) return;
    // Grant order, then activation order; fixed before the first cancel.
    Array<uint64_t> targets(w.ctx->host, AGES_MEM_TEMP);
    for (const Grant& g : a->grants) {
        if (g.active_count <= 0) continue;
        const ages_ab_ability_def* d = ability_def(g.def);
        const tags::Span own = def_tags(d, d->asset_tags);
        bool has_with = with.count == 0, has_without = false;
        for (uint32_t i = 0; i < own.count; ++i) {
            has_with = has_with || tag_matches_any(w.ctx->dict, own.ids[i], with);
            has_without = has_without || tag_matches_any(w.ctx->dict, own.ids[i], without);
        }
        if (has_with && !has_without) activations_of(*a, g.handle, targets);
    }
    for (uint64_t h : targets)
        if (h != ignore) abilities_end_one(w, h, true);
}

/* ---- input and events ------------------------------------------------------ */

void abilities_input(World& w, uint64_t actor, int32_t input_id, bool pressed)
{
    Actor* a = actor_from(w, actor);
    if (!a || input_id < 0) return;
    Array<uint64_t> grants(w.ctx->host, AGES_MEM_TEMP);
    for (const Grant& g : a->grants)
        if (g.input_id == input_id) grants.push(g.handle);
    for (uint64_t h : grants) {
        Grant* g = grant_find(w, h, nullptr);
        if (!g) continue;
        g->input_pressed = pressed ? 1u : 0u;
        net_on_input(w, *a, *g, pressed);
        g = grant_find(w, h, nullptr);
        if (!g) continue;
        if (g->active_count > 0) {
            for (const Activation& act : a->activations) {
                if (act.grant != h) continue;
                ages_ab_event e = make_event(*a, AGES_AB_EV_INPUT);
                e.handle = act.handle;
                e.handle2 = h;
                e.i0 = input_id;
                e.i1 = pressed ? 1 : 0;
                emit(w, *a, e);
            }
        } else if (pressed) {
            ages_ab_activate_result result;
            try_grant(w, *a, h, nullptr, 0, &result);
        }
    }
}

uint32_t abilities_event(World& w, const ages_ab_gameplay_event& event)
{
    const uint64_t target = event.target.id;
    Actor* a = actor_from(w, target);
    if (!a || event.tag == AGES_TAG_NONE) return 0;
    uint32_t triggered = 0;
    Array<uint64_t> grants(w.ctx->host, AGES_MEM_TEMP);
    uint32_t tag = event.tag;
    for (int depth = 0; tag != AGES_TAG_NONE && depth < 64; ++depth, tag = w.ctx->dict.parent(tag)) {
        grants.clear();
        copy_handles(grants, a->grants);
        for (uint64_t h : grants) {
            const Grant* g = grant_find(w, h, nullptr);
            if (!g || !may_trigger(w, *a, *g)) continue;
            const ages_ab_ability_def* d = ability_def(g->def);
            const ages_ab_trigger* list = def_span<ages_ab_trigger>(d, d->triggers);
            bool listens = false;
            for (uint32_t i = 0; i < d->triggers.count; ++i)
                listens = listens || (list[i].tag == tag && list[i].source == AGES_AB_TRIGGER_GAMEPLAY_EVENT);
            if (!listens) continue;
            ages_ab_activate_result result;
            internal_try(w, *a, h, &event, ages_ab_pkey{}, AGES_AB_ACTMODE_AUTHORITY, &result);
            if (result.result == AGES_AB_ACT_OK) ++triggered;
        }
    }
    // Echoed after the triggers, so an ability they started sees it too.
    ages_ab_event e = make_event(*a, AGES_AB_EV_GAMEPLAY_EVENT);
    e.other = event.instigator;
    e.tag = event.tag;
    e.f0 = event.magnitude;
    e.user = event.user;
    e.pos = event.origin;
    emit(w, *a, e);
    return triggered;
}

/* ---- hooks from effects, tags and the frame -------------------------------- */

void abl_on_effect_grants(World& w, Actor& a, ActiveEffect& effect)
{
    const ages_ab_effect_def* def = reinterpret_cast<const ages_ab_effect_def*>(effect.def->blob);
    const ages_ab_granted_ability* list = def_span<ages_ab_granted_ability>(def, def->granted_abilities);
    for (uint32_t i = 0; i < def->granted_abilities.count; ++i) {
        const Asset* ability = w.ctx->find(list[i].ability, AGES_AB_ASSET_ABILITY);
        // Still granted by this effect (kept through inhibition): not twice.
        if (!ability || actor_has_grant_from(w, a, effect.handle, list[i].ability)) continue;
        GiveParams p;
        p.def = ability;
        p.source_object = effect.spec.source_object;
        p.granted_by_effect = effect.handle;
        p.removal_policy = uint32_t(list[i].removal_policy);
        // Levels are whole numbers here, as in the original.
        p.level = float(int32_t(scalable_value(*w.ctx, list[i].level, effect.spec.level)));
        p.input_id = list[i].input_id;
        const uint64_t grant = abilities_give(w, a, p, true);
        if (grant) effect.grants.push(grant);
    }
}

void abl_on_effect_removed(World& w, Actor&, ActiveEffect& effect)
{
    Array<uint64_t> grants(w.ctx->host, AGES_MEM_TEMP);
    for (uint64_t h : effect.grants) grants.push(h);
    for (uint64_t h : grants) {
        const Grant* g = grant_find(w, h, nullptr);
        if (!g) continue;
        if (g->removal_policy == AGES_AB_GRANTED_ABILITY_CANCEL_IMMEDIATELY) abilities_clear(w, h, false);
        else if (g->removal_policy == AGES_AB_GRANTED_ABILITY_REMOVE_ON_END) abilities_clear(w, h, true);
    }
}

void abl_cancel_with_tags(World& w, Actor& a, tags::Span with, tags::Span without, Activation* ignore)
{
    if (!a.activations.size()) return;
    if (!w.in_range) {
        abilities_cancel_matching(w, a.handle, with, without, ignore ? ignore->handle : 0);
        return;
    }
    DeferredItem item = {};
    item.kind = kDeferCancel;
    item.actor = a.handle;
    item.b = ignore ? ignore->handle : 0;
    ages_tag_set& in = item.spec.dynamic_asset_tags;
    ages_tag_set& out = item.spec.dynamic_granted_tags;
    for (uint32_t i = 0; i < with.count && in.count < AGES_TAG_SET_MAX; ++i) in.ids[in.count++] = with.ids[i];
    for (uint32_t i = 0; i < without.count && out.count < AGES_TAG_SET_MAX; ++i) out.ids[out.count++] = without.ids[i];
    if (with.count > AGES_TAG_SET_MAX || without.count > AGES_TAG_SET_MAX)
        logf(*w.ctx, AGES_LOG_WARN, "cancel inside a frame uses only the first %u tags of each list", AGES_TAG_SET_MAX);
    defer(w, a, item);
}

void abl_on_tags_changed(World& w, Actor& a, const tags::CountChange* changes, uint32_t n)
{
    if (!a.grants.size()) return;
    for (uint32_t c = 0; c < n; ++c) {
        // Only a tag appearing or disappearing triggers.
        if ((changes[c].old_count > 0) == (changes[c].new_count > 0)) continue;
        bool listens = false;
        for (const Grant& g : a.grants) {
            const ages_ab_ability_def* d = ability_def(g.def);
            const ages_ab_trigger* list = def_span<ages_ab_trigger>(d, d->triggers);
            for (uint32_t i = 0; i < d->triggers.count && !listens; ++i)
                listens = list[i].tag == changes[c].tag && tag_event_trigger(list[i]);
            if (listens) break;
        }
        if (!listens) continue;
        DeferredItem item = {};
        item.kind = kDeferTagTrigger;
        item.actor = a.handle;
        item.a = changes[c].tag;
        item.i = changes[c].new_count > 0 ? changes[c].new_count : 0;
        defer(w, a, item);
    }
}

void abl_run_deferred(World& w, Actor& a, const DeferredItem& item)
{
    switch (item.kind) {
    case kDeferPassive: {
        Grant* g = grant_find(w, item.a, nullptr);
        if (!g || (g->flags & kGrantClearPending)) break;
        ++g->lock;
        ages_ab_activate_result result;
        internal_try(w, a, item.a, nullptr, ages_ab_pkey{}, AGES_AB_ACTMODE_AUTHORITY, &result);
        unlock(w, item.a);
        break;
    }
    case kDeferTagTrigger:
        run_tag_trigger(w, a, uint32_t(item.a), item.i);
        break;
    case kDeferAutoEnd:
        abilities_end_one(w, item.a, false);
        break;
    case kDeferCancel: {
        const ages_tag_set& in = item.spec.dynamic_asset_tags;
        const ages_tag_set& out = item.spec.dynamic_granted_tags;
        abilities_cancel_matching(w, a.handle, tags::Span{in.ids, in.count}, tags::Span{out.ids, out.count}, item.b);
        break;
    }
    default:
        break;
    }
}

}  // namespace ab
}  // namespace ages
