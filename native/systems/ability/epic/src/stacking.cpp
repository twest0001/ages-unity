// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/GameplayEffect.cpp
//           (FindStackableActiveGameplayEffect, HandleActiveGameplayEffectStackOverflow, the stacking
//            branch of FActiveGameplayEffectsContainer::ApplyGameplayEffectSpec)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

#include "effects_internal.hpp"

namespace ages {
namespace ab {

ActiveEffect* stacking_find(Actor& a, const Asset& def, const ages_ab_effect_spec& spec)
{
    const ages_ab_effect_def& d = effect_def(def);
    if (d.stacking_type == AGES_AB_STACK_NONE || d.duration_policy == AGES_AB_DURATION_INSTANT) return nullptr;
    for (ActiveEffect* e : a.effects) {
        if (e->def != &def || (e->flags & (kEffectRemoving | kEffectReplicated | kEffectExpiring))) continue;
        if (d.stacking_type == AGES_AB_STACK_BY_TARGET || (spec.source.id && e->spec.source.id == spec.source.id))
            return e;
    }
    return nullptr;
}

bool stacking_overflow(World& w, Actor& a, ActiveEffect& incoming, uint64_t existing, int32_t old_count)
{
    const Asset& def = *incoming.def;
    const ages_ab_effect_def& d = effect_def(def);
    const bool deny = (d.flags & AGES_AB_EFF_DENY_OVERFLOW_APPLICATION) != 0;
    const bool clear = (d.flags & AGES_AB_EFF_CLEAR_STACK_ON_OVERFLOW) != 0;
    const bool at_limit = old_count >= d.stack_limit;
    const uint64_t* overflow = span_at<uint64_t>(def, d.overflow_effects);
    for (uint32_t i = 0; i < d.overflow_effects.count; ++i) {
        ages_ab_effect_spec spec = effect_linked_spec(incoming, overflow[i], true);
        ApplyExtra extra;
        extra.copy_tags_from = &incoming;
        effects_apply(w, spec, extra);
    }
    const bool proceed = !deny || (!at_limit && !clear);
    if (deny && clear && existing && !(incoming.flags & kEffectPredicted)) effects_remove(w, existing, -1, false);
    (void)a;
    return proceed;
}

ages_ab_apply_result stacking_apply(World& w, Actor& a, ActiveEffect& e, ActiveEffect& incoming)
{
    const Asset& def = *e.def;
    const ages_ab_effect_def& d = effect_def(def);
    ages_ab_apply_result result = {{0}, AGES_AB_APPLY_STACKED, 0};
    const uint64_t handle = e.handle;
    const int32_t old_count = e.spec.stack_count;
    const int64_t added = incoming.spec.stack_count;
    int64_t count = int64_t(old_count) + added;
    const int32_t limit = d.stack_limit;

    if (limit > 0 && (old_count >= limit || count > limit)) {
        if (!stacking_overflow(w, a, incoming, handle, old_count)) {
            result.result = AGES_AB_APPLY_BLOCKED_OVERFLOW;
            return result;
        }
        if (effect_from(w, handle) != &e) {  // the overflow handling removed it
            result.result = AGES_AB_APPLY_BLOCKED_OVERFLOW;
            return result;
        }
    }
    if (limit > 0 && count > limit) count = limit;
    if (count > 0x7FFFFFFF) count = 0x7FFFFFFF;

    const double now = now_of(w);
    const float remaining = e.duration < 0.0f ? 0.0f : float(e.start_time + double(e.duration) - now);

    // The new spec replaces the old one; the handle and granted abilities stay.
    const bool was_live = (e.flags & kEffectLiveSource) != 0;
    e.spec = incoming.spec;
    e.spec.stack_count = int32_t(count);
    e.data.clear();
    if (!e.data.resize(incoming.data.size())) return result;
    if (incoming.data.size()) memcpy(e.data.data(), incoming.data.data(), size_t(incoming.data.size()) * 4u);
    e.src_explicit = incoming.src_explicit;
    e.src_expanded = incoming.src_expanded;
    e.src_actor = incoming.src_actor;
    e.mags = incoming.mags;
    e.caps = incoming.caps;
    if (!was_live) effect_add_dependent(w, e);

    if (e.duration >= 0.0f) {
        const float carry =
            d.stack_duration_policy == AGES_AB_STACK_DURATION_EXTEND && remaining > 0.0f ? remaining : 0.0f;
        e.duration = effect_duration(w, e, carry);
        if (d.stack_duration_policy != AGES_AB_STACK_DURATION_NEVER_REFRESH) e.start_time = now;
    }
    const bool reset_period = e.period > 0.0f && d.stack_period_policy != AGES_AB_STACK_PERIOD_NEVER_RESET;
    if (reset_period) effect_reset_period(e, now);

    effect_update_mods(w, a, e);
    effect_emit(w, a, e, AGES_AB_EV_EFFECT_STACK_CHANGED, int32_t(count), old_count, 0.0f, 0.0f);
    net_mark_dirty(w, a);
    if (!(d.flags & AGES_AB_EFF_SUPPRESS_STACKING_CUES) && !(e.flags & kEffectInhibited)) {
        effect_cue_events(w, a, e, AGES_AB_CUE_ON_ACTIVE);
        effect_cue_events(w, a, e, AGES_AB_CUE_WHILE_ACTIVE);
    }
    attr_flush(w, a, handle);
    if (reset_period && (d.flags & AGES_AB_EFF_EXECUTE_PERIOD_ON_APPLICATION) && !(e.flags & kEffectInhibited)
        && effect_from(w, handle) == &e)
        effect_periodic_execute(w, a, e);

    result.effect.id = handle;
    result.stack_count = int32_t(count);
    return result;
}

}  // namespace ab
}  // namespace ages
