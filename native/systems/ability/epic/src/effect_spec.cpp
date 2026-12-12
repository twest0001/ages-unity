// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/GameplayEffect.cpp
//           (FGameplayEffectSpec::Initialize, InitializeFromLinkedSpec, CaptureDataFromSource,
//            FGameplayEffectModifierMagnitude::AttemptCalculateMagnitude, FAttributeBasedFloat::CalculateMagnitude,
//            FCustomCalculationBasedFloat::CalculateMagnitude, FGameplayEffectSpec::CalculateDuration)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

// The outgoing spec: captured tags and attributes, magnitudes and duration.
#include "effects_internal.hpp"

namespace ages {
namespace ab {

namespace {

// Append the expansion (self + parents) of data[at, at + count) to data.
bool expand_tail(const tags::Dictionary& dict, Array<uint32_t>& data, uint32_t at, uint32_t count, uint32_t* expanded)
{
    const uint32_t out = data.size();
    if (!dict.loaded()) {
        if (!data.resize(out + count)) return false;
        for (uint32_t i = 0; i < count; ++i) data[out + i] = data[at + i];
        *expanded = count;
        return true;
    }
    uint32_t capacity = 256;
    for (;;) {
        if (!data.resize(out + capacity)) return false;
        const uint32_t need = dict.expand(tags::Span{data.data() + at, count}, data.data() + out, capacity);
        if (need <= capacity) {
            *expanded = need;
            return data.resize(out + need);
        }
        capacity = need;
    }
}

}  // namespace

float capture_value(const Actor& actor, const ActiveEffect&, const CaptureSlot& s)
{
    const int32_t column = attr_index(actor, s.attribute);
    if (column < 0) return 0.0f;
    const float base = actor.base[uint32_t(column)];
    if (s.attr_calc == AGES_AB_ATTRCALC_BASE) return base;
    float value = actor.current[uint32_t(column)];
    const bool filtered = s.source_filter_count || s.target_filter_count;
    if (s.attr_calc == AGES_AB_ATTRCALC_UP_TO_CHANNEL || filtered) {
        EvalFilter filter;
        if (s.attr_calc == AGES_AB_ATTRCALC_UP_TO_CHANNEL) filter.max_channel = s.final_channel;
        filter.source = tags::Span{s.source_filter, s.source_filter_count};
        filter.target = tags::Span{s.target_filter, s.target_filter_count};
        value = aggregator_evaluate_filtered(actor, uint32_t(column), base, filter);
    }
    return s.attr_calc == AGES_AB_ATTRCALC_BONUS ? value - base : value;
}

CalcInput calc_input(World& w, ActiveEffect& e, Actor& target, const CalcUse& use, TagList& spec_tags)
{
    asset_tags_of(e, spec_tags);
    spec_tags.expand(w.ctx->dict);
    CalcInput in = {};
    in.world = &w;
    in.captures = e.captured() + use.begin;
    in.capture_count = use.count;
    in.spec = &e.spec;
    in.effect.id = e.handle;
    in.source = e.spec.source;
    in.target = e.spec.target;
    in.level = e.spec.level;
    in.stacks = float(e.spec.stack_count);
    in.ability_level = e.spec.ability_level;
    in.duration = e.duration;
    in.period = e.period;
    in.source_tags = e.source_expanded();
    in.target_tags = target.tags.expanded_tags();
    in.spec_tags = spec_tags.expanded_span();
    return in;
}

float read_magnitude(World& w, ActiveEffect& e, uint32_t index)
{
    const LinkedEffect& l = linked_effect(*e.def);
    const Context& ctx = *w.ctx;
    const ages_ab_magnitude& m = span_at<ages_ab_magnitude>(*e.def, effect_def(*e.def).magnitudes)[index];
    const float level = e.spec.level;
    float value = 0.0f;
    switch (m.kind) {
    case AGES_AB_MAG_SCALABLE: return scalable_value(ctx, m.scalable, level);
    case AGES_AB_MAG_ATTRIBUTE:
        value = e.captured()[l.mags[index].begin];
        if (m.lookup_curve_row) value = curve_eval(ctx, m.lookup_curve_row, value);
        return scalable_value(ctx, m.coefficient, level) * (value + scalable_value(ctx, m.pre_add, level))
            + scalable_value(ctx, m.post_add, level);
    case AGES_AB_MAG_CUSTOM: {
        // Native and random programs need the main thread: keep the last value.
        if (w.in_range && l.needs_main) return e.mag_values()[index];
        const Asset* calc = ctx.find(l.mags[index].calc);
        Actor* target = actor_from(w, e.spec.target.id);
        if (!calc || !calc->blob || !target) return e.mag_values()[index];
        TagList spec_tags;
        const CalcInput in = calc_input(w, e, *target, l.mags[index], spec_tags);
        ages_ab_calc_result r;
        if (!calc_run(*calc, in, &r)) return e.mag_values()[index];
        value = scalable_value(ctx, m.coefficient, level) * (r.value + scalable_value(ctx, m.pre_add, level))
            + scalable_value(ctx, m.post_add, level);
        return m.lookup_curve_row ? curve_eval(ctx, m.lookup_curve_row, value) : value;
    }
    case AGES_AB_MAG_SET_BY_CALLER:
        for (uint32_t i = 0; i < e.spec.sbc_count && i < 4; ++i)
            if (e.spec.sbc_tags[i] == m.set_by_caller_tag) return e.spec.sbc_values[i];
        if (e.flags & kEffectTemporary)
            logf(ctx, AGES_LOG_WARN, "effect %llu: set-by-caller #%08x was not set",
                 static_cast<unsigned long long>(e.def->id), m.set_by_caller_tag);
        return 0.0f;
    default: return 0.0f;
    }
}

void effect_recompute(World& w, ActiveEffect& e, Actor& target)
{
    const LinkedEffect& l = linked_effect(*e.def);
    if (l.live_source || l.live_target) {
        // Inside RANGE another actor's attributes are off limits; its values were
        // refreshed at frame_begin.
        Actor* source = e.spec.source.id == target.handle ? &target
            : (w.in_range ? nullptr : actor_from(w, e.spec.source.id));
        for (uint32_t i = 0; i < l.slots.size(); ++i) {
            const CaptureSlot& s = l.slots[i];
            if (s.snapshot) continue;
            const Actor* from = s.source == AGES_AB_CAPTURE_SOURCE ? source : &target;
            if (from) e.captured()[i] = capture_value(*from, e, s);
        }
    }
    const uint32_t n = effect_def(*e.def).magnitudes.count;
    for (uint32_t i = 0; i < n && i < e.mags; ++i) e.mag_values()[i] = read_magnitude(w, e, i);
}

bool effect_capture(World& w, ActiveEffect& e, const Asset& def, const ages_ab_effect_spec& spec, const Actor* source,
                    Actor& target, const ActiveEffect* copy_tags_from)
{
    e.def = &def;
    e.spec = spec;
    e.handle = 0;
    e.flags = 0;
    e.parent = 0;
    e.parent_stacks = -1;
    e.duration = -1.0f;
    e.period = 0.0f;
    e.start_time = e.next_period = e.period_origin = 0.0;
    e.period_count = e.start_seq = e.order_seq = e.frame_stamp = 0;
    e.frame_execs = 0;
    e.children.clear();
    e.grants.clear();

    // Captured source tags: the source actor's tags plus the spec's own
    // (definition asset tags, dynamic ones and the applying ability's).
    TagList own;
    asset_tags_of(e, own);
    if (spec.ability_def) {
        const Asset* ability = w.ctx->find(spec.ability_def, AGES_AB_ASSET_ABILITY);
        if (ability) {
            const tags::Span t = tag_span(*ability, reinterpret_cast<const ages_ab_ability_def*>(ability->blob)->asset_tags);
            own.add(t.ids, t.count);
        }
    }
    tags::Span actor_tags;
    if (copy_tags_from) actor_tags = copy_tags_from->source_actor();
    else if (source) actor_tags = source->tags.explicit_tags();

    e.data.clear();
    uint32_t a = 0, b = 0;
    while (a < actor_tags.count || b < own.n) {
        uint32_t next;
        if (b >= own.n || (a < actor_tags.count && actor_tags.ids[a] <= own.ids[b])) {
            next = actor_tags.ids[a++];
            if (b < own.n && own.ids[b] == next) ++b;
        } else {
            next = own.ids[b++];
        }
        if (!e.data.push(next)) return false;
    }
    e.src_explicit = e.data.size();
    if (!expand_tail(w.ctx->dict, e.data, 0, e.src_explicit, &e.src_expanded)) return false;
    e.src_actor = actor_tags.count;
    for (uint32_t i = 0; i < actor_tags.count; ++i)
        if (!e.data.push(actor_tags.ids[i])) return false;

    const LinkedEffect& l = linked_effect(def);
    e.mags = effect_def(def).magnitudes.count;
    e.caps = l.slots.size();
    if (!e.data.resize(e.tag_words() + e.mags + e.caps)) return false;
    for (uint32_t i = 0; i < e.caps; ++i) {
        const CaptureSlot& s = l.slots[i];
        const Actor* from = s.source == AGES_AB_CAPTURE_SOURCE ? source : &target;
        e.captured()[i] = from ? capture_value(*from, e, s) : 0.0f;
    }
    if (l.live_source) e.flags |= kEffectLiveSource;
    if (l.live_target) e.flags |= kEffectLiveTarget;
    e.flags |= kEffectTemporary;
    for (uint32_t i = 0; i < e.mags; ++i) e.mag_values()[i] = read_magnitude(w, e, i);
    const ages_ab_effect_def& d = effect_def(def);
    if (d.duration_policy != AGES_AB_DURATION_INSTANT) {
        const float period = scalable_value(*w.ctx, d.period, spec.level);
        e.period = period > 0.0f ? period : 0.0f;
    }
    return true;
}

float effect_duration(World&, ActiveEffect& e, float carry)
{
    const ages_ab_effect_def& d = effect_def(*e.def);
    if (d.duration_policy != AGES_AB_DURATION_HAS) return -1.0f;
    float duration = e.mag_values()[d.duration_magnitude] + carry;
    if (!(duration > 0.0f)) duration = 0.1f;
    if (d.max_duration_magnitude != AGES_AB_INDEX_NONE) {
        const float max = e.mag_values()[d.max_duration_magnitude];
        if (max > 0.0f && duration > max) duration = max;
    }
    return duration;
}

ages_ab_effect_spec effect_linked_spec(const ActiveEffect& from, uint64_t def, bool copy_set_by_caller)
{
    ages_ab_effect_spec s = {};
    s.def = def;
    s.target = from.spec.target;
    s.source = from.spec.source;
    s.causer = from.spec.causer;
    s.source_object = from.spec.source_object;
    s.ability_def = from.spec.ability_def;
    s.activation = from.spec.activation;
    s.level = from.spec.level;
    s.ability_level = from.spec.ability_level;
    s.stack_count = 1;
    s.flags = from.spec.flags;
    s.pkey = from.spec.pkey;
    s.origin = from.spec.origin;
    s.normal = from.spec.normal;
    if (copy_set_by_caller) {
        s.sbc_count = from.spec.sbc_count;
        for (uint32_t i = 0; i < 4; ++i) {
            s.sbc_tags[i] = from.spec.sbc_tags[i];
            s.sbc_values[i] = from.spec.sbc_values[i];
        }
    }
    return s;
}

}  // namespace ab
}  // namespace ages
