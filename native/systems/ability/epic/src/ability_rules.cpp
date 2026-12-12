// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/
//           Private/Abilities/GameplayAbility.cpp (CanActivateAbility, ShouldActivateAbility,
//           DoesAbilitySatisfyTagRequirements, CheckCooldown, CheckCost, CommitCheck,
//           CommitAbility, GetCooldownTimeRemainingAndDuration),
//           Private/AbilitySystemComponent.cpp (CanApplyAttributeModifiers)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
#include "ability_rules.hpp"

#include "iface_effects.hpp"

namespace ages {
namespace ab {

namespace {

const ages_ab_effect_def* effect_def(const Asset* asset)
{
    return reinterpret_cast<const ages_ab_effect_def*>(asset->blob);
}

// HasAny / HasAll on the owner's tags (parents included).
bool owner_has_any(const Actor& a, tags::Span list)
{
    for (uint32_t i = 0; i < list.count; ++i)
        if (a.tags.count(list.ids[i]) > 0) return true;
    return false;
}

// The first explicit owner tag that matches the list (what the original reports).
uint32_t first_owned_match(const World& w, const Actor& a, tags::Span list)
{
    const tags::Span owned = a.tags.explicit_tags();
    for (uint32_t i = 0; i < owned.count; ++i)
        if (tag_matches_any(w.ctx->dict, owned.ids[i], list)) return owned.ids[i];
    return AGES_TAG_NONE;
}

bool set_matches_any(const World& w, const ages_tag_set& have, tags::Span list, uint32_t* which)
{
    for (uint32_t i = 0; i < have.count && i < AGES_TAG_SET_MAX; ++i)
        if (tag_matches_any(w.ctx->dict, have.ids[i], list)) {
            *which = have.ids[i];
            return true;
        }
    return false;
}

bool set_has(const World& w, const ages_tag_set& have, uint32_t wanted)
{
    const tags::Span one{&wanted, 1};
    uint32_t which = 0;
    return set_matches_any(w, have, one, &which);
}

bool block(uint32_t* fail_tag, uint32_t tag)
{
    if (fail_tag) *fail_tag = tag;
    return false;
}

}  // namespace

bool tag_matches_any(const tags::Dictionary& dict, uint32_t tag, tags::Span list)
{
    // The dictionary is a validated tree; the bound only guards a bad one.
    for (int depth = 0; tag != AGES_TAG_NONE && depth < 64; ++depth) {
        for (uint32_t i = 0; i < list.count; ++i)
            if (list.ids[i] == tag) return true;
        tag = dict.parent(tag);
    }
    return false;
}

bool ability_tags_match_any(const World& w, const Grant& g, tags::Span list)
{
    const ages_ab_ability_def* d = ability_def(g.def);
    const tags::Span own = def_tags(d, d->asset_tags);
    for (uint32_t i = 0; i < own.count; ++i)
        if (tag_matches_any(w.ctx->dict, own.ids[i], list)) return true;
    for (uint32_t i = 0; i < g.dynamic_tags.count && i < AGES_TAG_SET_MAX; ++i)
        if (tag_matches_any(w.ctx->dict, g.dynamic_tags.ids[i], list)) return true;
    return false;
}

bool ability_tags_satisfied(const World& w, const Actor& a, const Grant& g, const ages_tag_set* source,
                            const ages_tag_set* target, uint32_t* fail_tag)
{
    const ages_ab_ability_def* d = ability_def(g.def);
    uint32_t which = AGES_TAG_NONE;

    // Blocked first: the ability's own tags, then the owner, source and target.
    const tags::Span blocked = a.blocked.explicit_tags();
    if (blocked.count) {
        const tags::Span own = def_tags(d, d->asset_tags);
        for (uint32_t i = 0; i < own.count; ++i)
            if (tag_matches_any(w.ctx->dict, own.ids[i], blocked)) return block(fail_tag, own.ids[i]);
        for (uint32_t i = 0; i < g.dynamic_tags.count && i < AGES_TAG_SET_MAX; ++i)
            if (tag_matches_any(w.ctx->dict, g.dynamic_tags.ids[i], blocked))
                return block(fail_tag, g.dynamic_tags.ids[i]);
    }
    const tags::Span activation_blocked = def_tags(d, d->activation_blocked_tags);
    if (owner_has_any(a, activation_blocked)) return block(fail_tag, first_owned_match(w, a, activation_blocked));
    if (source && set_matches_any(w, *source, def_tags(d, d->source_blocked_tags), &which)) return block(fail_tag, which);
    if (target && set_matches_any(w, *target, def_tags(d, d->target_blocked_tags), &which)) return block(fail_tag, which);

    // Then everything required.
    const tags::Span required = def_tags(d, d->activation_required_tags);
    for (uint32_t i = 0; i < required.count; ++i)
        if (a.tags.count(required.ids[i]) <= 0) return block(fail_tag, required.ids[i]);
    if (source) {
        const tags::Span need = def_tags(d, d->source_required_tags);
        for (uint32_t i = 0; i < need.count; ++i)
            if (!set_has(w, *source, need.ids[i])) return block(fail_tag, need.ids[i]);
    }
    if (target) {
        const tags::Span need = def_tags(d, d->target_required_tags);
        for (uint32_t i = 0; i < need.count; ++i)
            if (!set_has(w, *target, need.ids[i])) return block(fail_tag, need.ids[i]);
    }
    return true;
}

bool ability_check_cooldown(World& w, const Actor& a, const Grant& g, uint32_t* fail_tag, float* remaining,
                            float* duration)
{
    if (remaining) *remaining = 0.0f;
    if (duration) *duration = 0.0f;
    const uint64_t id = ability_def(g.def)->cooldown_effect;
    if (!id) return true;
    const Asset* effect = w.ctx->find(id, AGES_AB_ASSET_EFFECT);
    if (!effect) return true;
    const ages_ab_effect_def* e = effect_def(effect);
    const tags::Span cooldown = def_tags(e, e->granted_tags);
    if (!cooldown.count || !owner_has_any(a, cooldown)) return true;

    if (fail_tag) *fail_tag = first_owned_match(w, a, cooldown);
    if (remaining || duration) {
        // The longest time left among effects that grant a cooldown tag.
        float longest = 0.0f, length = 0.0f;
        for (const ActiveEffect* active : a.effects) {
            if (active->flags & (kEffectRemoving | kEffectInhibited)) continue;
            const ages_ab_effect_def* def = effect_def(active->def);
            const tags::Span granted = def_tags(def, def->granted_tags);
            bool grants = false;
            for (uint32_t i = 0; i < granted.count && !grants; ++i)
                grants = tag_matches_any(w.ctx->dict, granted.ids[i], cooldown);
            const ages_tag_set& extra = active->spec.dynamic_granted_tags;
            for (uint32_t i = 0; i < extra.count && i < AGES_TAG_SET_MAX && !grants; ++i)
                grants = tag_matches_any(w.ctx->dict, extra.ids[i], cooldown);
            if (!grants) continue;
            const float left = effects_time_remaining(w, *active);
            if (left < 0.0f || (longest >= 0.0f && left > longest)) {
                longest = left;
                length = active->duration;
            }
        }
        if (remaining) *remaining = longest;
        if (duration) *duration = length;
    }
    return false;
}

bool ability_check_cost(World& w, const Actor& a, const Grant& g)
{
    const uint64_t id = ability_def(g.def)->cost_effect;
    if (!id) return true;
    // CanApplyAttributeModifiers: every additive modifier must leave the value >= 0.
    Array<PreviewMod> mods(w.ctx->host, AGES_MEM_TEMP);
    if (!effects_preview(w, ability_effect_spec(a, g, id, 0), mods)) return false;
    for (const PreviewMod& m : mods) {
        if (m.op != AGES_AB_MOD_ADD_BASE || attr_index(a, m.attribute) < 0) continue;
        if (attr_current(a, m.attribute) + m.magnitude < 0.0f) return false;
    }
    return true;
}

int32_t ability_can_activate(World& w, Actor& a, const Grant& g, const ages_tag_set* source, const ages_tag_set* target,
                             uint32_t* fail_tag)
{
    const ages_ab_ability_def* d = ability_def(g.def);
    if (fail_tag) *fail_tag = AGES_TAG_NONE;

    // 1. Role and security policy.
    const bool authority = w.desc.net_mode != AGES_AB_NET_CLIENT;
    if (a.role == AGES_AB_ROLE_SIMULATED) return AGES_AB_ACT_FAILED_NET_POLICY;
    if (!authority && (d->net_security == AGES_AB_NETSEC_SERVER_ONLY ||
                       d->net_security == AGES_AB_NETSEC_SERVER_ONLY_EXECUTION))
        return AGES_AB_ACT_FAILED_NET_POLICY;
    // 2. User activation inhibited.
    if (a.activation_inhibit) return AGES_AB_ACT_FAILED_INHIBITED;
    // 3. Cooldown. 4. Cost. 5. Tags.
    if (!ability_check_cooldown(w, a, g, fail_tag, nullptr, nullptr)) return AGES_AB_ACT_FAILED_COOLDOWN;
    if (!ability_check_cost(w, a, g)) return AGES_AB_ACT_FAILED_COST;
    if (!ability_tags_satisfied(w, a, g, source, target, fail_tag)) return AGES_AB_ACT_FAILED_TAGS;
    return AGES_AB_ACT_OK;
}

bool ability_blocked_active(const Grant& g)
{
    const ages_ab_ability_def* d = ability_def(g.def);
    return d->instancing == AGES_AB_INSTANCE_PER_ACTOR && g.active_count > 0 && !(d->flags & AGES_AB_ABL_RETRIGGER);
}

ages_ab_effect_spec ability_effect_spec(const Actor& a, const Grant& g, uint64_t effect, uint64_t activation)
{
    ages_ab_effect_spec s = {};
    s.def = effect;
    s.target.id = a.handle;
    s.source.id = a.handle;
    s.source_object = g.source_object;
    s.ability_def = g.def->id;
    s.activation.id = activation;
    s.level = g.level;
    s.ability_level = g.level;
    return s;
}

void abilities_check(World& w, Actor& a, const Grant& g, ages_ab_can_activate* out, uint32_t* out_fail_tag)
{
    *out = {};
    uint32_t fail = AGES_TAG_NONE;
    out->result = ability_can_activate(w, a, g, nullptr, nullptr, &fail);
    if (out->result == AGES_AB_ACT_OK && ability_blocked_active(g)) out->result = AGES_AB_ACT_FAILED_ACTIVE;
    // The original also refuses the execution policy here for server-only abilities.
    const ages_ab_ability_def* d = ability_def(g.def);
    if (w.desc.net_mode == AGES_AB_NET_CLIENT && d->net_execution == AGES_AB_NETEXEC_SERVER_ONLY) {
        out->result = AGES_AB_ACT_FAILED_NET_POLICY;
        fail = AGES_TAG_NONE;
    }
    out->fail_tag = fail;
    ability_check_cooldown(w, a, g, nullptr, &out->cooldown_remaining, &out->cooldown_duration);
    if (out_fail_tag) *out_fail_tag = fail;
}

int32_t abilities_commit_one(World& w, uint64_t activation, uint32_t flags)
{
    Actor* a = nullptr;
    const Activation* act = activation_find(w, activation, &a);
    if (!act || (act->flags & AGES_AB_ACTIVATION_ENDING)) return AGES_AB_ACT_FAILED_INVALID;
    const uint64_t grant = act->grant;
    const Grant* g = grant_find(w, grant, nullptr);
    if (!g) return AGES_AB_ACT_FAILED_INVALID;

    uint32_t what = flags & AGES_AB_COMMIT_ALL;
    if (!what) what = AGES_AB_COMMIT_ALL;
    // Last chance to fail: cooldown, then cost (not input inhibition, not tags).
    if ((what & AGES_AB_COMMIT_COOLDOWN) && !ability_check_cooldown(w, *a, *g, nullptr, nullptr, nullptr))
        return AGES_AB_ACT_FAILED_COOLDOWN;
    if ((what & AGES_AB_COMMIT_COST) && !ability_check_cost(w, *a, *g)) return AGES_AB_ACT_FAILED_COST;
    if (flags & AGES_AB_COMMIT_CHECK_ONLY) return AGES_AB_ACT_OK;

    const ages_ab_ability_def* d = ability_def(g->def);
    const uint64_t cooldown = what & AGES_AB_COMMIT_COOLDOWN ? d->cooldown_effect : 0;
    const uint64_t cost = what & AGES_AB_COMMIT_COST ? d->cost_effect : 0;
    // Both specs are built before either applies: applying can move the grant.
    ages_ab_effect_spec cooldown_spec = ability_effect_spec(*a, *g, cooldown, activation);
    ages_ab_effect_spec cost_spec = ability_effect_spec(*a, *g, cost, activation);
    cooldown_spec.pkey = cost_spec.pkey = act->pkey;
    if (cooldown) effects_apply(w, cooldown_spec);
    if (cost) effects_apply(w, cost_spec);

    Activation* now = activation_find(w, activation, &a);
    if (now) {
        if (what & AGES_AB_COMMIT_COST) now->flags |= AGES_AB_ACTIVATION_COMMITTED_COST;
        if (what & AGES_AB_COMMIT_COOLDOWN) now->flags |= AGES_AB_ACTIVATION_COMMITTED_COOLDOWN;
        ages_ab_event e = make_event(*a, AGES_AB_EV_ABILITY_COMMITTED);
        e.handle = activation;
        e.handle2 = grant;
        e.asset = d->header.id;
        e.i0 = int32_t(what);
        emit(w, *a, e);
    }
    return AGES_AB_ACT_OK;
}

}  // namespace ab
}  // namespace ages
