// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/GameplayEffect.cpp
//           (FActiveGameplayEffectsContainer: ApplyGameplayEffectSpec, InternalExecuteMod,
//            ExecuteActiveEffectsFrom, CheckDuration, ExecutePeriodicGameplayEffect,
//            InternalRemoveActiveGameplayEffect, OnActiveGameplayEffectAdded/Removed, CanApplyAttributeModifiers);
//           Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/AbilitySystemComponent.cpp (ApplyGameplayEffectSpecToSelf);
//           Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/GameplayEffectComponents/*.cpp (chance, custom can apply, immunity, remove other,
//            target tag requirements, additional effects, cancel/block ability tags, abilities)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

#include "effects_internal.hpp"

namespace ages {
namespace ab {

namespace {

constexpr uint32_t kMaxApplyDepth = 16;
constexpr uint32_t kDefaultCatchup = 8;

bool client_world(const World& w) { return w.desc.net_mode == AGES_AB_NET_CLIENT; }

void block(World& w, Actor& t, const ActiveEffect& e, int32_t reason, uint64_t by)
{
    ages_ab_event ev = make_event(t, AGES_AB_EV_EFFECT_BLOCKED);
    ev.other = e.spec.source;
    ev.asset = e.def->id;
    ev.handle = by;
    ev.i0 = reason;
    emit(w, t, ev);
}

CueParams cue_params(const World& w, const ActiveEffect& e, const ages_ab_effect_cue& cue)
{
    CueParams p = {};
    p.instigator = e.spec.source;
    p.causer = e.spec.causer;
    p.handle = e.handle;
    p.asset = e.def->id;
    p.level = e.spec.level;
    p.ability_level = e.spec.ability_level;
    p.raw_magnitude = e.spec.level;
    if (cue.magnitude_attribute) {
        p.raw_magnitude = 0.0f;
        const ages_ab_effect_def& d = effect_def(*e.def);
        const ages_ab_modifier* mods = span_at<ages_ab_modifier>(*e.def, d.modifiers);
        for (uint32_t i = 0; i < d.modifiers.count; ++i)
            if (mods[i].attribute == cue.magnitude_attribute) {
                p.raw_magnitude = e.mag_values()[mods[i].magnitude];
                break;
            }
    }
    const float range = cue.max_level - cue.min_level;
    float t = range != 0.0f ? (e.spec.level - cue.min_level) / range : (e.spec.level >= cue.max_level ? 1.0f : 0.0f);
    p.normalized_magnitude = t > 1.0f ? 1.0f : (t > 0.0f ? t : 0.0f);
    p.location = e.spec.origin;
    p.normal = e.spec.normal;
    p.predicted = (e.flags & kEffectPredicted) ? 1 : 0;
    (void)w;
    return p;
}

bool has_cancel(const ages_ab_effect_def& d) { return d.cancel_with_tags.count || d.cancel_without_tags.count; }

void cancel_abilities(World& w, Actor& a, const ActiveEffect& e)
{
    const ages_ab_effect_def& d = effect_def(*e.def);
    abl_cancel_with_tags(w, a, tag_span(*e.def, d.cancel_with_tags), tag_span(*e.def, d.cancel_without_tags), nullptr);
}

// Removal that touches other actors or abilities waits for the main thread.
bool needs_main_removal(const ActiveEffect& e)
{
    const ages_ab_effect_def& d = effect_def(*e.def);
    return d.on_complete_always.count || d.on_complete_normal.count || d.on_complete_prematurely.count
        || d.granted_abilities.count || !e.children.empty() || !e.grants.empty();
}

bool remove_effect(World& w, Actor& a, ActiveEffect& e, int32_t stacks, bool expired)
{
    if (e.flags & kEffectRemoving) return false;
    const uint64_t handle = e.handle;
    if (stacks > 0 && e.spec.stack_count > stacks) {
        const int32_t old = e.spec.stack_count;
        e.spec.stack_count -= stacks;
        effect_update_mods(w, a, e);
        effect_emit(w, a, e, AGES_AB_EV_EFFECT_STACK_CHANGED, e.spec.stack_count, old, 0.0f, 0.0f);
        net_mark_dirty(w, a);
        attr_flush(w, a, handle);
        return true;
    }
    if (stacks == 0) return true;
    e.flags |= kEffectRemoving;
    if (!(e.flags & kEffectInhibited)) effect_deactivate(w, a, e);
    else if (!e.grants.empty()) abl_on_effect_removed(w, a, e);
    for (uint32_t i = 0; i < a.effects.size(); ++i)
        if (a.effects[i] == &e) {
            a.effects.remove_at(i);
            break;
        }
    if (w.in_range) a.freed_effects.push(handle);
    else w.graveyard.push(handle);
    effect_emit(w, a, e, AGES_AB_EV_EFFECT_REMOVED, expired ? 1 : 0, expired ? 0 : 1, 0.0f, 0.0f);
    net_mark_dirty(w, a);
    attr_flush(w, a, handle);
    actor_tags_process(w, a);

    const ages_ab_effect_def& d = effect_def(*e.def);
    if (!client_world(w) || a.role == AGES_AB_ROLE_AUTHORITY) {
        effect_apply_list(w, a, e, expired ? d.on_complete_normal : d.on_complete_prematurely);
        effect_apply_list(w, a, e, d.on_complete_always);
    }
    for (uint32_t i = 0; i < e.children.size(); ++i) {
        ActiveEffect* child = effect_from(w, e.children[i]);
        if (child && child->parent == handle) effects_remove(w, child->handle, child->parent_stacks, false);
    }
    return true;
}

}  // namespace

// cue_add / cue_remove own the cue tag on the actor and the looping count.
void effect_cues_attach(World& w, Actor& a, ActiveEffect& e)
{
    const ages_ab_effect_def& d = effect_def(*e.def);
    const ages_ab_effect_cue* cues = span_at<ages_ab_effect_cue>(*e.def, d.cues);
    for (uint32_t c = 0; c < d.cues.count; ++c) {
        const CueParams p = cue_params(w, e, cues[c]);
        const uint32_t* t = span_at<uint32_t>(*e.def, cues[c].tags);
        for (uint32_t i = 0; i < cues[c].tags.count; ++i)
            if (cue_add(w, a, t[i])) {
                cue_emit(w, a, AGES_AB_CUE_ON_ACTIVE, t[i], p);
                cue_emit(w, a, AGES_AB_CUE_WHILE_ACTIVE, t[i], p);
            }
    }
}

void effect_cues_detach(World& w, Actor& a, ActiveEffect& e)
{
    const ages_ab_effect_def& d = effect_def(*e.def);
    const ages_ab_effect_cue* cues = span_at<ages_ab_effect_cue>(*e.def, d.cues);
    for (uint32_t c = 0; c < d.cues.count; ++c) {
        const CueParams p = cue_params(w, e, cues[c]);
        const uint32_t* t = span_at<uint32_t>(*e.def, cues[c].tags);
        for (uint32_t i = 0; i < cues[c].tags.count; ++i)
            if (cue_remove(w, a, t[i])) cue_emit(w, a, AGES_AB_CUE_REMOVED, t[i], p);
    }
}

// Effect-granted and blocked-ability tags. Rebuild writes the containers directly.
void tags_apply(World& w, Actor& a, ActiveEffect& e, int32_t delta, bool rebuild)
{
    const ages_ab_effect_def& d = effect_def(*e.def);
    const auto granted = [&](uint32_t tag) {
        if (rebuild) a.tags.update(w.ctx->dict, tag, delta, a.changes);
        else actor_tags_add(w, a, tag, delta, false);
    };
    const uint32_t* t = span_at<uint32_t>(*e.def, d.granted_tags);
    for (uint32_t i = 0; i < d.granted_tags.count; ++i) granted(t[i]);
    uint32_t ids[AGES_TAG_SET_MAX];
    const uint32_t n = sorted_ids(e.spec.dynamic_granted_tags, ids);
    for (uint32_t i = 0; i < n; ++i) granted(ids[i]);
    const uint32_t* blocked = span_at<uint32_t>(*e.def, d.blocked_ability_tags);
    for (uint32_t i = 0; i < d.blocked_ability_tags.count; ++i) {
        if (rebuild) a.blocked.update(w.ctx->dict, blocked[i], delta, a.changes);
        else actor_blocked_add(w, a, blocked[i], delta, false);
    }
}


void effect_tags(World& w, Actor& a, ActiveEffect& e, int32_t delta) { tags_apply(w, a, e, delta, false); }

void add_mods(World&, Actor& a, ActiveEffect& e)
{
    const ages_ab_effect_def& d = effect_def(*e.def);
    if (e.period > 0.0f) return;  // periodic effects execute instead
    const ages_ab_modifier* mods = span_at<ages_ab_modifier>(*e.def, d.modifiers);
    const bool factor = (d.flags & AGES_AB_EFF_FACTOR_IN_STACK_COUNT) != 0;
    for (uint32_t i = 0; i < d.modifiers.count; ++i) {
        const int32_t column = attr_index(a, mods[i].attribute);
        if (column < 0) continue;
        float magnitude = e.mag_values()[mods[i].magnitude];
        if (factor) magnitude = stacked_magnitude(magnitude, e.spec.stack_count, mods[i].op);
        aggregator_add(a, AggMod{&e, i, mods[i].op, mods[i].channel, magnitude, uint32_t(column)});
        attr_mark_dirty(a, uint32_t(column));
    }
}

ActiveEffect* effect_from(World& w, uint64_t effect)
{
    if (!w.effect_ids.valid(effect)) return nullptr;
    const uint32_t i = HandlePool::index(effect);
    ActiveEffect* e = i < w.effects.size() ? w.effects[i] : nullptr;
    return e && e->handle == effect && !(e->flags & kEffectRemoving) ? e : nullptr;
}

ActiveEffect* effect_temp(World& w)
{
    if (w.temps_used == w.temps.size()) {
        ActiveEffect* e = w.host.create<ActiveEffect>(w.host);
        if (!e || !w.temps.push(e)) {
            if (e) w.host.destroy(e);
            return nullptr;
        }
    }
    return w.temps[w.temps_used++];
}

ActiveEffect* effect_store_new(World& w)
{
    const uint64_t handle = w.effect_ids.alloc();
    if (!handle) return nullptr;
    const uint32_t i = HandlePool::index(handle);
    ActiveEffect* e = effect_pool_take(w);
    if (!e || (i >= w.effects.size() && !w.effects.resize(i + 1))) {
        if (e) effect_pool_give(w, e);
        w.effect_ids.free(handle);
        return nullptr;
    }
    e->handle = handle;
    w.effects[i] = e;
    return e;
}

void effect_collect_freed(World& w, Actor& a)
{
    for (const uint64_t h : a.freed_effects) w.graveyard.push(h);
    a.freed_effects.clear();
}

void effects_collect(World& w)
{
    for (uint32_t k = 0; k < w.graveyard.size(); ++k) {
        const uint64_t handle = w.graveyard[k];
        const uint32_t i = HandlePool::index(handle);
        ActiveEffect* e = i < w.effects.size() ? w.effects[i] : nullptr;
        if (!e || e->handle != handle) continue;
        w.effects[i] = nullptr;
        w.effect_ids.free(handle);
        effect_pool_give(w, e);
    }
    w.graveyard.clear();
}

void effect_emit(World& w, Actor& a, const ActiveEffect& e, int32_t kind, int32_t i0, int32_t i1, float f0, float f1)
{
    ages_ab_event ev = make_event(a, kind);
    ev.handle = e.handle;
    ev.asset = e.def->id;
    ev.other = e.spec.source;
    ev.i0 = i0;
    ev.i1 = i1;
    ev.f0 = f0;
    ev.f1 = f1;
    emit(w, a, ev);
}

void effect_cue_events(World& w, Actor& a, ActiveEffect& e, int32_t cue_event)
{
    const ages_ab_effect_def& d = effect_def(*e.def);
    const ages_ab_effect_cue* cues = span_at<ages_ab_effect_cue>(*e.def, d.cues);
    for (uint32_t c = 0; c < d.cues.count; ++c) {
        const CueParams p = cue_params(w, e, cues[c]);
        const uint32_t* t = span_at<uint32_t>(*e.def, cues[c].tags);
        for (uint32_t i = 0; i < cues[c].tags.count; ++i) cue_emit(w, a, cue_event, t[i], p);
    }
}

void effect_activate(World& w, Actor& a, ActiveEffect& e, bool rebuild)
{
    if (!rebuild) e.order_seq = ++a.order_seq;
    add_mods(w, a, e);
    tags_apply(w, a, e, 1, rebuild);
    if (rebuild) return;  // cue counts, cue tags and grants are saved state
    effect_cues_attach(w, a, e);
    if (!(e.flags & kEffectReplicated) && effect_def(*e.def).granted_abilities.count) {
        if (w.in_range) {
            DeferredItem item = {};
            item.kind = kDeferGrants;
            item.actor = a.handle;
            item.a = e.handle;
            defer(w, a, item);
        } else {
            abl_on_effect_grants(w, a, e);
        }
    }
}

void effect_deactivate(World& w, Actor& a, ActiveEffect& e)
{
    aggregator_remove_effect(a, &e);
    effect_tags(w, a, e, -1);
    effect_cues_detach(w, a, e);
    if (!e.grants.empty()) abl_on_effect_removed(w, a, e);
}

void effect_update_mods(World& w, Actor& a, ActiveEffect& e)
{
    const ages_ab_effect_def& d = effect_def(*e.def);
    const ages_ab_modifier* mods = span_at<ages_ab_modifier>(*e.def, d.modifiers);
    const bool factor = (d.flags & AGES_AB_EFF_FACTOR_IN_STACK_COUNT) != 0;
    for (AggMod& mod : a.mods) {
        if (mod.effect != &e) continue;
        float magnitude = e.mag_values()[mods[mod.modifier].magnitude];
        if (factor) magnitude = stacked_magnitude(magnitude, e.spec.stack_count, mod.op);
        mod.magnitude = magnitude;
        attr_mark_dirty(a, mod.column);  // tags that gate the mod may have changed too
    }
    (void)w;
}

void effect_add_dependent(World& w, ActiveEffect& e)
{
    if (!(e.flags & kEffectLiveSource) || e.spec.source.id == e.spec.target.id) return;
    Actor* source = actor_from(w, e.spec.source.id);
    if (!source) return;
    uint32_t at = 0;
    while (at < source->dependents.size() && source->dependents[at].effect < e.handle) ++at;
    if (at < source->dependents.size() && source->dependents[at].effect == e.handle) return;
    source->dependents.insert(at, Dependent{e.handle});
}

void effect_reset_period(ActiveEffect& e, double now)
{
    e.period_origin = now;
    e.period_count = 1;
    e.next_period = now + double(e.period);
}

void effect_apply_conditionals(World& w, Actor& a, ActiveEffect& e, const ages_ab_span& list, uint64_t parent)
{
    const ages_ab_conditional_effect* c = span_at<ages_ab_conditional_effect>(*e.def, list);
    const bool copy = (effect_def(*e.def).flags & AGES_AB_EFF_COPY_DATA_FROM_ORIGINAL_SPEC) != 0;
    for (uint32_t i = 0; i < list.count; ++i) {
        if (!tags::has_all(e.source_expanded(), tag_span(*e.def, c[i].required_source_tags))) continue;
        const ages_ab_effect_spec spec = effect_linked_spec(e, c[i].effect, copy);
        ApplyExtra extra;
        if (copy) extra.copy_tags_from = &e;
        if (parent && c[i].removal_policy == AGES_AB_GRANTED_EFFECT_REMOVE_ON_END) {
            extra.parent = parent;
            extra.parent_stacks = c[i].stack_count_to_remove;
        }
        effects_apply(w, spec, extra);
    }
    (void)a;
}

void effect_apply_list(World& w, Actor&, ActiveEffect& e, const ages_ab_span& list)
{
    const uint64_t* ids = span_at<uint64_t>(*e.def, list);
    for (uint32_t i = 0; i < list.count; ++i) {
        ApplyExtra extra;
        extra.copy_tags_from = &e;
        effects_apply(w, effect_linked_spec(e, ids[i], true), extra);
    }
}

void effect_execute(World& w, Actor& a, ActiveEffect& e, bool periodic)
{
    effect_recompute(w, e, a);
    const Asset& def = *e.def;
    const ages_ab_effect_def& d = effect_def(def);
    const LinkedEffect& l = linked_effect(def);
    const bool factor = (d.flags & AGES_AB_EFF_FACTOR_IN_STACK_COUNT) != 0;
    const uint64_t handle = e.handle;
    bool success = false;

    const ages_ab_modifier* mods = span_at<ages_ab_modifier>(def, d.modifiers);
    for (uint32_t i = 0; i < d.modifiers.count; ++i) {
        const ages_ab_modifier& m = mods[i];
        if (!reqs_met(def, m.source_tags, e.source_explicit(), e.source_expanded())) continue;
        if (!reqs_met(def, m.target_tags, a.tags.explicit_tags(), a.tags.expanded_tags())) continue;
        float magnitude = e.mag_values()[m.magnitude];
        if (factor) magnitude = stacked_magnitude(magnitude, e.spec.stack_count, m.op);
        success |= attr_execute(w, a, m.attribute, m.op, magnitude, handle, &e);
    }
    const ages_ab_execution* execs = span_at<ages_ab_execution>(def, d.executions);
    for (uint32_t k = 0; k < d.executions.count; ++k) {
        const Asset* calc = w.ctx->find(l.execs[k].calc);
        if (!calc || !calc->blob) continue;
        TagList spec_tags;
        const CalcInput in = calc_input(w, e, a, l.execs[k], spec_tags);
        ages_ab_calc_result r;
        if (!calc_run(*calc, in, &r)) continue;
        for (uint32_t i = 0; i < r.mod_count; ++i) {
            float magnitude = r.mods[i].magnitude;
            if (e.spec.stack_count > 1) magnitude = stacked_magnitude(magnitude, e.spec.stack_count, r.mods[i].op);
            success |= attr_execute(w, a, r.mods[i].attribute, r.mods[i].op, magnitude, handle, &e);
        }
        effect_apply_conditionals(w, a, e, execs[k].conditional_effects, 0);
    }

    const bool modifies = d.modifiers.count || d.executions.count;
    if (!(d.flags & AGES_AB_EFF_REQUIRE_MOD_SUCCESS_FOR_CUES) || !modifies || success)
        effect_cue_events(w, a, e, AGES_AB_CUE_EXECUTED);
    effect_emit(w, a, e, AGES_AB_EV_EFFECT_EXECUTED, periodic ? 1 : 0, 0, 0.0f, 0.0f);
    if (d.cancel_abilities_mode == AGES_AB_CANCEL_ON_EXECUTION && has_cancel(d)) cancel_abilities(w, a, e);
    actor_tags_process(w, a);
}

void effect_periodic_execute(World& w, Actor& a, ActiveEffect& e)
{
    if (e.flags & (kEffectInhibited | kEffectRemoving | kEffectReplicated)) return;
    if (w.in_range && (linked_effect(*e.def).needs_main || schema_of(a).native_rules)) {
        DeferredItem item = {};
        item.kind = kDeferExecute;
        item.actor = a.handle;
        item.a = e.handle;
        defer(w, a, item);
        return;
    }
    effect_execute(w, a, e, true);
}

namespace {

// Padding and unused slots are zeroed: the spec is saved byte for byte.
ages_ab_effect_spec canonical_spec(const ages_ab_effect_spec& in)
{
    ages_ab_effect_spec s = in;
    if (s.stack_count <= 0) s.stack_count = 1;
    if (s.sbc_count > 4) s.sbc_count = 4;
    for (uint32_t i = s.sbc_count; i < 4; ++i) {
        s.sbc_tags[i] = 0;
        s.sbc_values[i] = 0.0f;
    }
    s._pad0 = 0;
    s.pkey._pad0 = 0;
    ages_tag_set* sets[] = {&s.dynamic_asset_tags, &s.dynamic_granted_tags};
    for (ages_tag_set* set : sets) {
        if (set->count > AGES_TAG_SET_MAX) set->count = AGES_TAG_SET_MAX;
        for (uint32_t i = set->count; i < AGES_TAG_SET_MAX; ++i) set->ids[i] = 0;
    }
    return s;
}

ages_ab_apply_result apply_captured(World& w, Actor& t, ActiveEffect& temp, const ApplyExtra& extra, bool predicted)
{
    ages_ab_apply_result result = {{0}, AGES_AB_APPLY_INVALID, 0};
    const Asset& def = *temp.def;
    const ages_ab_effect_def& d = effect_def(def);
    const auto blocked = [&](int32_t reason, uint64_t by) {
        block(w, t, temp, reason, by);
        result.result = reason;
        return result;
    };

    for (const ActiveEffect* e : t.effects) {
        if (e->flags & (kEffectInhibited | kEffectRemoving)) continue;
        const ages_ab_effect_def& other = effect_def(*e->def);
        const ages_ab_effect_query* q = span_at<ages_ab_effect_query>(*e->def, other.immunity_queries);
        for (uint32_t i = 0; i < other.immunity_queries.count; ++i)
            if (effect_query_matches(w, *e->def, q[i], temp)) return blocked(AGES_AB_APPLY_BLOCKED_IMMUNITY, e->handle);
    }
    const tags::Span owned = t.tags.explicit_tags(), owned_expanded = t.tags.expanded_tags();
    if (!reqs_met(def, d.application_reqs, owned, owned_expanded)
        || (!reqs_empty(d.removal_reqs) && reqs_met(def, d.removal_reqs, owned, owned_expanded)))
        return blocked(AGES_AB_APPLY_BLOCKED_TAGS, 0);
    const float chance = scalable_value(*w.ctx, d.chance_to_apply, temp.spec.level);
    if (chance < 1.0f && !predicted && w.rng.next_float() >= chance) return blocked(AGES_AB_APPLY_BLOCKED_CHANCE, 0);
    const LinkedEffect& l = linked_effect(def);
    for (uint32_t k = 0; k < l.can_apply.size(); ++k) {
        const Asset* calc = w.ctx->find(l.can_apply[k].calc);
        if (!calc || !calc->blob) return blocked(AGES_AB_APPLY_BLOCKED_CUSTOM, 0);
        TagList spec_tags;
        const CalcInput in = calc_input(w, temp, t, l.can_apply[k], spec_tags);
        ages_ab_calc_result r;
        if (!calc_run(*calc, in, &r) || r.value == 0.0f) return blocked(AGES_AB_APPLY_BLOCKED_CUSTOM, 0);
    }
    const ages_ab_modifier* mods = span_at<ages_ab_modifier>(def, d.modifiers);
    for (uint32_t i = 0; i < d.modifiers.count; ++i)
        if (attr_index(t, mods[i].attribute) < 0) return result;

    const bool instant = d.duration_policy == AGES_AB_DURATION_INSTANT && !predicted;
    if (instant) {
        effect_execute(w, t, temp, false);
        result.result = AGES_AB_APPLY_EXECUTED;
        result.stack_count = temp.spec.stack_count;
        return result;
    }

    if (ActiveEffect* existing = stacking_find(t, def, temp.spec)) return stacking_apply(w, t, *existing, temp);
    if (d.stacking_type != AGES_AB_STACK_NONE && d.stack_limit > 0 && temp.spec.stack_count > d.stack_limit) {
        if (!stacking_overflow(w, t, temp, 0, 0)) return blocked(AGES_AB_APPLY_BLOCKED_OVERFLOW, 0);
        temp.spec.stack_count = d.stack_limit;
    }

    ActiveEffect* e = effect_store_new(w);
    if (!e || !t.effects.push(e) || !e->data.resize(temp.data.size())) return result;
    const uint64_t handle = e->handle;
    if (temp.data.size()) memcpy(e->data.data(), temp.data.data(), size_t(temp.data.size()) * 4u);
    e->def = temp.def;
    e->spec = temp.spec;
    e->src_explicit = temp.src_explicit;
    e->src_expanded = temp.src_expanded;
    e->src_actor = temp.src_actor;
    e->mags = temp.mags;
    e->caps = temp.caps;
    e->duration = temp.duration;
    e->period = temp.period;
    e->flags = (temp.flags & (kEffectLiveSource | kEffectLiveTarget)) | (predicted ? kEffectPredicted : 0u);
    const double now = now_of(w);
    e->start_time = now;
    if (e->period > 0.0f) effect_reset_period(*e, now);
    e->start_seq = w.frame_seq;
    if (extra.parent) {
        if (ActiveEffect* parent = effect_from(w, extra.parent)) {
            e->parent = extra.parent;
            e->parent_stacks = extra.parent_stacks;
            parent->children.push(handle);
        }
    }
    effect_add_dependent(w, *e);
    if (!reqs_empty(d.ongoing_reqs) && !reqs_met(def, d.ongoing_reqs, owned, owned_expanded))
        e->flags |= kEffectInhibited;
    effect_emit(w, t, *e, AGES_AB_EV_EFFECT_APPLIED, e->spec.stack_count, predicted ? 1 : 0, e->duration, e->spec.level);
    net_mark_dirty(w, t);
    if (!(e->flags & kEffectInhibited)) effect_activate(w, t, *e, false);
    // The server's execute is never sent back, so a predicted instant effect
    // (treated as infinite) plays its Executed cue now.
    if (predicted && d.duration_policy == AGES_AB_DURATION_INSTANT && effect_from(w, handle))
        effect_cue_events(w, t, *e, AGES_AB_CUE_EXECUTED);
    attr_flush(w, t, handle);
    actor_tags_process(w, t);
    result.effect.id = handle;
    result.result = AGES_AB_APPLY_NEW;
    result.stack_count = e->spec.stack_count;
    if (e->period > 0.0f && (d.flags & AGES_AB_EFF_EXECUTE_PERIOD_ON_APPLICATION) && effect_from(w, handle))
        effect_periodic_execute(w, t, *e);
    return result;
}

// What a successful application of any kind sets off.
void after_application(World& w, Actor& t, ActiveEffect& temp, const ages_ab_apply_result& result)
{
    const Asset& def = *temp.def;
    const ages_ab_effect_def& d = effect_def(def);
    const bool authority = !client_world(w) || t.role == AGES_AB_ROLE_AUTHORITY;

    effect_apply_conditionals(w, t, temp, d.on_application_effects, result.effect.id);

    if (authority && d.remove_other_queries.count) {
        const ages_ab_effect_query* q = span_at<ages_ab_effect_query>(def, d.remove_other_queries);
        for (uint32_t i = 0; i < t.effects.size();) {
            ActiveEffect* e = t.effects[i];
            bool matches = false;
            if (e->def != &def)
                for (uint32_t k = 0; k < d.remove_other_queries.count && !matches; ++k)
                    matches = effect_query_matches(w, def, q[k], *e);
            if (matches) effects_remove(w, e->handle, -1, false);
            if (i < t.effects.size() && t.effects[i] == e) ++i;
        }
    }
    if (d.cancel_abilities_mode == AGES_AB_CANCEL_ON_APPLICATION && has_cancel(d)) cancel_abilities(w, t, temp);
}

}  // namespace

ages_ab_apply_result effects_apply(World& w, const ages_ab_effect_spec& in, const ApplyExtra& extra)
{
    ages_ab_apply_result result = {{0}, AGES_AB_APPLY_INVALID, 0};
    Actor* t = actor_from(w, in.target.id);
    if (!t) return result;
    if (w.in_range) {  // library-internal application from a periodic execution
        DeferredItem item = {};
        item.kind = kDeferApply;
        item.i = extra.parent_stacks;
        item.actor = t->handle;
        item.a = extra.parent;
        item.b = extra.copy_tags_from ? extra.copy_tags_from->handle : 0;
        item.spec = in;
        defer(w, *t, item);
        result.result = AGES_AB_APPLY_EXECUTED;
        return result;
    }
    const Asset* def = w.ctx->find(in.def, AGES_AB_ASSET_EFFECT);
    if (!def) return result;
    if (w.depth >= kMaxApplyDepth) {
        logf(*w.ctx, AGES_LOG_ERROR, "effect %llu: application chain is too deep",
             static_cast<unsigned long long>(in.def));
        return result;
    }

    ages_ab_effect_spec spec = canonical_spec(in);
    Actor* source = spec.source.id ? actor_from(w, spec.source.id) : nullptr;
    if (spec.activation.id && source) {  // the activation supplies the key and the ability
        for (const Activation& act : source->activations) {
            if (act.handle != spec.activation.id) continue;
            if (!spec.pkey.current) spec.pkey = act.pkey;
            if (!spec.ability_def)
                for (const Grant& g : source->grants)
                    if (g.handle == act.grant) spec.ability_def = g.def->id;
        }
    }

    const bool keyed = client_world(w) && net_key_predictive(w, spec.pkey);
    if (client_world(w) && t->role != AGES_AB_ROLE_AUTHORITY && !keyed) {
        result.result = AGES_AB_APPLY_NOT_AUTHORITY;
        return result;
    }
    const bool predicted = keyed && t->role != AGES_AB_ROLE_AUTHORITY;
    const ages_ab_effect_def& d = effect_def(*def);
    if (predicted && d.duration_policy != AGES_AB_DURATION_INSTANT && scalable_value(*w.ctx, d.period, spec.level) > 0.0f) {
        result.result = AGES_AB_APPLY_NOT_AUTHORITY;  // periodic effects are not predicted
        return result;
    }

    ActiveEffect* temp = effect_temp(w);
    if (!temp) return result;
    ++w.depth;
    if (effect_capture(w, *temp, *def, spec, source, *t, extra.copy_tags_from)) {
        if (predicted) temp->flags |= kEffectPredicted;
        temp->duration = effect_duration(w, *temp, 0.0f);
        result = apply_captured(w, *t, *temp, extra, predicted);
        if (result.result >= 0) {
            if (keyed) {
                const JournalEntry entry = {kJournalEffect, spec.stack_count, t->handle, result.effect.id, 0, 0};
                net_journal_record(w, spec.pkey, entry);
            }
            after_application(w, *t, *temp, result);
            actor_tags_process(w, *t);
        }
    }
    --w.depth;
    effect_temp_release(w);
    return result;
}

bool effects_remove(World& w, uint64_t effect, int32_t stacks, bool expired)
{
    ActiveEffect* e = effect_from(w, effect);
    if (!e) return false;
    Actor* a = actor_from(w, e->spec.target.id);
    if (!a) return false;
    const bool full = stacks < 0 || stacks >= e->spec.stack_count;
    if (w.in_range && full && needs_main_removal(*e)) {
        e->flags |= kEffectExpiring;
        DeferredItem item = {};
        item.kind = kDeferRemoveEffect;
        item.i = stacks;
        item.actor = a->handle;
        item.a = effect;
        item.b = expired ? 1 : 0;
        defer(w, *a, item);
        return true;
    }
    return remove_effect(w, *a, *e, stacks, expired);
}

uint32_t effects_remove_matching(World& w, Actor& a, const ages_ab_effect_filter& filter, int32_t stacks)
{
    uint32_t removed = 0;
    for (uint32_t i = 0; i < a.effects.size();) {
        ActiveEffect* e = a.effects[i];
        if (effects_matches(w, *e, filter) && effects_remove(w, e->handle, stacks, false)) ++removed;
        if (i < a.effects.size() && a.effects[i] == e) ++i;
    }
    return removed;
}

void effects_set_level(World& w, ActiveEffect& e, float level)
{
    Actor* a = actor_from(w, e.spec.target.id);
    if (!a) return;
    e.spec.level = level;
    effect_recompute(w, e, *a);
    effect_update_mods(w, *a, e);
    net_mark_dirty(w, *a);
    attr_flush(w, *a, e.handle);
}

void effects_set_inhibited(World& w, ActiveEffect& e, bool inhibited)
{
    Actor* a = actor_from(w, e.spec.target.id);
    if (!a || inhibited == ((e.flags & kEffectInhibited) != 0)) return;
    const uint64_t handle = e.handle;
    effect_emit(w, *a, e, AGES_AB_EV_EFFECT_INHIBITION, inhibited ? 1 : 0, 0, 0.0f, 0.0f);
    net_mark_dirty(w, *a);
    if (inhibited) {
        e.flags |= kEffectInhibited;
        effect_deactivate(w, *a, e);
        attr_flush(w, *a, handle);
        return;
    }
    e.flags &= ~kEffectInhibited;
    effect_recompute(w, e, *a);
    effect_activate(w, *a, e, false);
    attr_flush(w, *a, handle);
    if (e.period <= 0.0f) return;
    const int32_t policy = effect_def(*e.def).period_inhibition_policy;
    if (policy == AGES_AB_PERIOD_INHIBIT_NEVER_RESET) return;
    effect_reset_period(e, now_of(w));
    if (policy == AGES_AB_PERIOD_INHIBIT_EXECUTE_AND_RESET) effect_periodic_execute(w, *a, e);
}

void effects_shift_time(World& w, ActiveEffect& e, float seconds)
{
    Actor* a = actor_from(w, e.spec.target.id);
    if (!a) return;
    e.start_time += double(seconds);
    effect_emit(w, *a, e, AGES_AB_EV_EFFECT_TIME_CHANGED, 0, 0, e.duration, effects_time_remaining(w, e));
    net_mark_dirty(w, *a);
}

float effects_time_remaining(const World& w, const ActiveEffect& e)
{
    if (e.duration < 0.0f) return -1.0f;
    const double left = e.start_time + double(e.duration) - now_of(w);
    return left > 0.0 ? float(left) : 0.0f;
}

void effects_info(const World& w, const ActiveEffect& e, ages_ab_effect_info* out)
{
    *out = ages_ab_effect_info{};
    out->size = sizeof *out;
    out->version = 1;
    out->def = e.def->id;
    out->target = e.spec.target;
    out->source = e.spec.source;
    out->level = e.spec.level;
    out->stack_count = e.spec.stack_count;
    out->duration = e.duration;
    out->time_remaining = effects_time_remaining(w, e);
    out->period = e.period;
    if (e.period > 0.0f) {
        const double left = e.next_period - now_of(w);
        out->period_remaining = left > 0.0 ? float(left) : 0.0f;
    }
    out->flags = ((e.flags & kEffectPredicted) ? AGES_AB_EFFECT_PREDICTED : 0u)
        | ((e.flags & kEffectInhibited) ? AGES_AB_EFFECT_INHIBITED : 0u);
    out->modifier_count = effect_def(*e.def).modifiers.count;
    out->pkey = e.spec.pkey;
    out->start_seq = e.start_seq;
}

bool effects_cooldown(const World& w, const Actor& a, tags::Span owning, float* remaining, float* duration)
{
    bool found = false;
    float best = 0.0f, best_duration = 0.0f;
    for (const ActiveEffect* e : a.effects) {
        if (e->flags & kEffectRemoving) continue;
        TagList granted;
        granted_tags_of(*e, granted);
        granted.expand(w.ctx->dict);
        if (!tags::has_any(granted.expanded_span(), owning)) continue;
        const float left = effects_time_remaining(w, *e);
        if (!found || left < 0.0f || (best >= 0.0f && left > best)) {
            best = left;
            best_duration = e->duration;
        }
        found = true;
    }
    if (remaining) *remaining = best;
    if (duration) *duration = best_duration;
    return found;
}

void effects_advance(World& w, Actor& a, double now)
{
    const uint32_t cap = w.desc.max_period_catchup ? w.desc.max_period_catchup : kDefaultCatchup;
    for (uint32_t guard = 0; guard < 4096; ++guard) {
        // The earliest due timer; a period goes before an expiry at the same time.
        ActiveEffect* next = nullptr;
        double when = 0.0;
        int kind = 0;
        for (ActiveEffect* e : a.effects) {
            if (e->flags & (kEffectRemoving | kEffectReplicated | kEffectPredicted | kEffectExpiring)) continue;
            for (int k = 0; k < 2; ++k) {
                if (k == 0 ? !(e->period > 0.0f) : !(e->duration >= 0.0f)) continue;
                const double t = k == 0 ? e->next_period : e->start_time + double(e->duration);
                if (t > now + kTimeTolerance) continue;
                if (!next || t < when - kTimeTolerance || (t <= when + kTimeTolerance && k < kind)) {
                    next = e;
                    when = t;
                    kind = k;
                }
            }
        }
        if (!next) return;
        ActiveEffect& e = *next;
        if (kind == 0) {
            if (e.frame_stamp != w.frame_seq) {
                e.frame_stamp = w.frame_seq;
                e.frame_execs = 0;
            }
            if (!(e.flags & kEffectInhibited) && e.frame_execs < cap) {
                ++e.frame_execs;
                ++e.period_count;
                e.next_period = e.period_origin + double(e.period_count) * double(e.period);
                effect_periodic_execute(w, a, e);
            } else {  // drop what is left of this frame but keep the phase
                double limit = now;
                if (e.duration >= 0.0f && e.start_time + double(e.duration) < limit)
                    limit = e.start_time + double(e.duration);
                const double done = __builtin_floor((limit + kTimeTolerance - e.period_origin) / double(e.period));
                if (!(done < 4.0e15)) {  // a damaged or absurd timer: restart the phase here
                    e.period_origin = limit;
                    e.period_count = 1;
                    e.next_period = limit + double(e.period);
                    continue;
                }
                uint64_t count = done > 0.0 ? uint64_t(done) + 1u : 1u;
                if (count <= e.period_count) count = e.period_count + 1;
                e.period_count = count;
                e.next_period = e.period_origin + double(count) * double(e.period);
            }
            continue;
        }
        const ages_ab_effect_def& d = effect_def(*e.def);
        const int32_t policy =
            d.stacking_type == AGES_AB_STACK_NONE ? AGES_AB_STACK_EXPIRE_CLEAR_ALL : d.stack_expiration_policy;
        if (policy == AGES_AB_STACK_EXPIRE_REFRESH) {
            e.start_time = when;
        } else if (policy == AGES_AB_STACK_EXPIRE_REMOVE_ONE_AND_REFRESH && e.spec.stack_count > 1) {
            e.start_time = when;
            effects_remove(w, e.handle, 1, true);
        } else {
            effects_remove(w, e.handle, -1, true);
        }
    }
}

void effects_tags_changed(World& w, Actor& a, const tags::CountChange*, uint32_t)
{
    for (uint32_t i = 0; i < a.effects.size();) {
        ActiveEffect* e = a.effects[i];
        if (!(e->flags & (kEffectRemoving | kEffectReplicated | kEffectExpiring))) {
            const ages_ab_effect_def& d = effect_def(*e->def);
            const tags::Span owned = a.tags.explicit_tags(), expanded = a.tags.expanded_tags();
            if (!reqs_empty(d.removal_reqs) && reqs_met(*e->def, d.removal_reqs, owned, expanded))
                effects_remove(w, e->handle, -1, false);
            else if (!reqs_empty(d.ongoing_reqs))
                effects_set_inhibited(w, *e, !reqs_met(*e->def, d.ongoing_reqs, owned, expanded));
        }
        if (i < a.effects.size() && a.effects[i] == e) ++i;
    }
}

void effects_run_deferred(World& w, Actor& a, const DeferredItem& item)
{
    switch (item.kind) {
    case kDeferApply: {
        ApplyExtra extra;
        extra.parent = item.a;
        extra.parent_stacks = item.i;
        if (item.b) extra.copy_tags_from = effect_from(w, item.b);
        effects_apply(w, item.spec, extra);
        break;
    }
    case kDeferExecute:
        if (ActiveEffect* e = effect_from(w, item.a))
            if (!(e->flags & kEffectInhibited)) effect_execute(w, a, *e, true);
        break;
    case kDeferRemoveEffect:
        if (ActiveEffect* e = effect_from(w, item.a)) {
            e->flags &= ~kEffectExpiring;
            effects_remove(w, item.a, item.i, item.b != 0);
        }
        break;
    case kDeferGrants:
        if (ActiveEffect* e = effect_from(w, item.a))
            if (!(e->flags & kEffectInhibited) && e->grants.empty()) abl_on_effect_grants(w, a, *e);
        break;
    default: break;
    }
}

void effects_refresh(World& w, ActiveEffect& e)
{
    Actor* a = actor_from(w, e.spec.target.id);
    if (!a) return;
    float before[64];
    const uint32_t n = e.mags < 64 ? e.mags : 64;
    for (uint32_t i = 0; i < n; ++i) before[i] = e.mag_values()[i];
    effect_recompute(w, e, *a);
    bool changed = e.mags > 64;
    for (uint32_t i = 0; i < n; ++i) changed |= before[i] != e.mag_values()[i];
    if (!changed || (e.flags & kEffectInhibited)) return;
    effect_update_mods(w, *a, e);
    net_mark_dirty(w, *a);
    attr_flush(w, *a, e.handle);
}

void effects_refresh_live_sources(World& w, Actor& a)
{
    for (uint32_t i = 0; i < a.effects.size(); ++i) {
        ActiveEffect* e = a.effects[i];
        if ((e->flags & kEffectLiveSource) && e->spec.source.id != a.handle
            && !(e->flags & (kEffectRemoving | kEffectReplicated)))
            effects_refresh(w, *e);
    }
}

namespace {

bool reads(const ActiveEffect& e, const Actor& a, int32_t side, const uint32_t* columns, uint32_t n)
{
    const LinkedEffect& l = linked_effect(*e.def);
    const SchemaLink& s = schema_of(a);
    for (const CaptureSlot& slot : l.slots) {
        if (slot.snapshot || slot.source != side) continue;
        for (uint32_t i = 0; i < n; ++i)
            if (s.attributes[columns[i]].id == slot.attribute) return true;
    }
    return false;
}

}  // namespace

void effects_attributes_changed(World& w, Actor& a, const uint32_t* columns, uint32_t n)
{
    for (uint32_t i = 0; i < a.effects.size(); ++i) {
        ActiveEffect* e = a.effects[i];
        if (e->flags & (kEffectRemoving | kEffectReplicated)) continue;
        if (((e->flags & kEffectLiveTarget) && reads(*e, a, AGES_AB_CAPTURE_TARGET, columns, n))
            || ((e->flags & kEffectLiveSource) && e->spec.source.id == a.handle
                && reads(*e, a, AGES_AB_CAPTURE_SOURCE, columns, n)))
            effects_refresh(w, *e);
    }
    if (w.in_range) return;  // other actors catch up at the next frame_begin
    for (uint32_t i = 0; i < a.dependents.size();) {
        ActiveEffect* e = effect_from(w, a.dependents[i].effect);
        if (!e || e->spec.source.id != a.handle) {
            a.dependents.remove_at(i);
            continue;
        }
        if (!(e->flags & kEffectReplicated) && reads(*e, a, AGES_AB_CAPTURE_SOURCE, columns, n)) effects_refresh(w, *e);
        ++i;
    }
}

void effects_destroy_all(World& w, Actor& a)
{
    for (ActiveEffect* e : a.effects) {
        e->flags |= kEffectRemoving;
        w.graveyard.push(e->handle);
    }
    a.effects.clear();
    effect_collect_freed(w, a);
}

bool effects_preview(World& w, const ages_ab_effect_spec& spec, Array<PreviewMod>& out)
{
    Actor* t = actor_from(w, spec.target.id);
    const Asset* def = w.ctx->find(spec.def, AGES_AB_ASSET_EFFECT);
    if (!t || !def || w.in_range) return false;
    ActiveEffect* temp = effect_temp(w);
    if (!temp) return false;
    const ages_ab_effect_spec s = canonical_spec(spec);
    bool ok = effect_capture(w, *temp, *def, s, actor_from(w, s.source.id), *t, nullptr);
    if (ok) {
        const ages_ab_effect_def& d = effect_def(*def);
        const ages_ab_modifier* mods = span_at<ages_ab_modifier>(*def, d.modifiers);
        for (uint32_t i = 0; i < d.modifiers.count && ok; ++i) {
            const ages_ab_modifier& m = mods[i];
            if (!reqs_met(*def, m.source_tags, temp->source_explicit(), temp->source_expanded())) continue;
            if (!reqs_met(*def, m.target_tags, t->tags.explicit_tags(), t->tags.expanded_tags())) continue;
            float magnitude = temp->mag_values()[m.magnitude];
            if (d.flags & AGES_AB_EFF_FACTOR_IN_STACK_COUNT)
                magnitude = stacked_magnitude(magnitude, s.stack_count, m.op);
            ok = out.push(PreviewMod{m.attribute, m.op, magnitude});
        }
    }
    effect_temp_release(w);
    return ok;
}

}  // namespace ab
}  // namespace ages
