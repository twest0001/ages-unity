// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/GameplayEffectAggregator.cpp
//           (FAggregatorMod::UpdateQualifies, FAggregatorModChannel::EvaluateWithBase, SumMods, MultiplyMods,
//            FAggregator::Evaluate, FAggregator::StaticExecModOnBaseValue);
//           Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/GameplayEffectTypes.cpp (GameplayEffectUtilities::ComputeStackedModifierMagnitude)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

#include "aggregator.hpp"
#include "tag_reqs.hpp"

namespace ages {
namespace ab {

namespace {

bool nearly_zero(float v) { return v < 1e-8f && v > -1e-8f; }

bool qualifies(const Actor& actor, const AggMod& mod, const EvalFilter& filter)
{
    const ActiveEffect& e = *mod.effect;
    const ages_ab_effect_def& d = effect_def(*e.def);
    const ages_ab_modifier& m = span_at<ages_ab_modifier>(*e.def, d.modifiers)[mod.modifier];
    // Empty requirements and filters pass without reading the tags (the
    // effect's tags live in a block of their own).
    if (!reqs_empty(m.source_tags) && !reqs_met(*e.def, m.source_tags, e.source_explicit(), e.source_expanded()))
        return false;
    if (!reqs_empty(m.target_tags)
        && !reqs_met(*e.def, m.target_tags, actor.tags.explicit_tags(), actor.tags.expanded_tags()))
        return false;
    if (filter.source.count && !tags::has_all(e.source_expanded(), filter.source)) return false;
    return !filter.target.count || tags::has_all(actor.tags.expanded_tags(), filter.target);
}

}  // namespace

float aggregator_evaluate_filtered(const Actor& actor, uint32_t column, float base, const EvalFilter& filter)
{
    if (actor.mods.empty()) return base;
    // One pass gathers every channel's terms.
    struct Channel {
        float add, mul, div, final_add, compound, override_value;
        bool used, overridden;
    } channels[AGES_AB_CHANNEL_COUNT];
    uint32_t used = 0;  // bit per channel
    for (const AggMod& mod : actor.mods) {
        if (mod.column != column || mod.channel > filter.max_channel || !qualifies(actor, mod, filter)) continue;
        Channel& c = channels[mod.channel];
        if (!(used & (1u << mod.channel))) {
            c = Channel{0.0f, 1.0f, 1.0f, 0.0f, 1.0f, 0.0f, true, false};
            used |= 1u << mod.channel;
        }
        switch (mod.op) {
        case AGES_AB_MOD_OVERRIDE:
            if (!c.overridden) {
                c.overridden = true;
                c.override_value = mod.magnitude;
            }
            break;
        case AGES_AB_MOD_ADD_BASE: c.add += mod.magnitude; break;
        case AGES_AB_MOD_MUL_ADDITIVE: c.mul += mod.magnitude - 1.0f; break;
        case AGES_AB_MOD_DIV_ADDITIVE: c.div += mod.magnitude - 1.0f; break;
        case AGES_AB_MOD_ADD_FINAL: c.final_add += mod.magnitude; break;
        case AGES_AB_MOD_MUL_COMPOUND: c.compound *= mod.magnitude; break;
        default: break;
        }
    }
    float value = base;
    for (uint32_t i = 0; i < AGES_AB_CHANNEL_COUNT; ++i) {
        if (!(used & (1u << i))) continue;
        const Channel& c = channels[i];
        if (c.overridden) {
            value = c.override_value;
            continue;
        }
        const float div = nearly_zero(c.div) ? 1.0f : c.div;
        value = (value + c.add) * c.mul / div * c.compound + c.final_add;
    }
    return value;
}

float aggregator_evaluate(const World&, const Actor& actor, uint32_t column, float base)
{
    return aggregator_evaluate_filtered(actor, column, base, EvalFilter());
}

uint32_t aggregator_describe(const World&, const Actor& actor, uint32_t column, ages_ab_mod_info* out,
                             uint32_t capacity)
{
    uint32_t n = 0;
    for (const AggMod& mod : actor.mods) {
        if (mod.column != column) continue;
        if (n < capacity) {
            out[n] = ages_ab_mod_info{};
            out[n].effect.id = mod.effect->handle;
            out[n].op = mod.op;
            out[n].channel = mod.channel;
            out[n].magnitude = mod.magnitude;
            out[n].qualifies = qualifies(actor, mod, EvalFilter()) ? 1 : 0;
        }
        ++n;
    }
    return n;
}

bool aggregator_add(Actor& actor, const AggMod& mod) { return actor.mods.push(mod); }

void aggregator_remove_effect(Actor& actor, const ActiveEffect* effect)
{
    uint32_t kept = 0;
    for (uint32_t i = 0; i < actor.mods.size(); ++i) {
        const AggMod mod = actor.mods[i];
        if (mod.effect == effect) attr_mark_dirty(actor, mod.column);
        else actor.mods[kept++] = mod;
    }
    actor.mods.resize(kept);
}

float exec_mod_on_base(float base, int32_t op, float magnitude)
{
    switch (op) {
    case AGES_AB_MOD_OVERRIDE: return magnitude;
    case AGES_AB_MOD_ADD_BASE:
    case AGES_AB_MOD_ADD_FINAL: return base + magnitude;
    case AGES_AB_MOD_MUL_ADDITIVE:
    case AGES_AB_MOD_MUL_COMPOUND: return base * magnitude;
    case AGES_AB_MOD_DIV_ADDITIVE: return nearly_zero(magnitude) ? base : base / magnitude;
    default: return base;
    }
}

float stacked_magnitude(float magnitude, int32_t stacks, int32_t op)
{
    if (op == AGES_AB_MOD_OVERRIDE) return magnitude;
    if (stacks < 1) stacks = 1;
    if (op == AGES_AB_MOD_MUL_COMPOUND) {
        float result = 1.0f, m = magnitude;
        for (uint32_t k = uint32_t(stacks); k; k >>= 1) {
            if (k & 1u) result *= m;
            m *= m;
        }
        return result;
    }
    const float bias = op == AGES_AB_MOD_ADD_BASE || op == AGES_AB_MOD_ADD_FINAL ? 0.0f : 1.0f;
    return (magnitude - bias) * float(stacks) + bias;
}

}  // namespace ab
}  // namespace ages
