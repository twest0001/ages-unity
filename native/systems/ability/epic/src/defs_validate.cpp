// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/GameplayEffect.cpp
//           (UGameplayEffect::IsDataValid, FGameplayEffectModifierMagnitude::GetAttributeCaptureDefinitions);
//           Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/GameplayEffectComponents/*.cpp (IsDataValid);
//           Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/Abilities/GameplayAbility.cpp (IsDataValid)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

// Structure checks and cross-reference resolution of EFFECT and ABILITY blobs.
#include "linked.hpp"

namespace ages {
namespace ab {

namespace {

bool finite_value(float v) { return v - v == 0.0f; }

struct Check {
    Host host;
    const uint8_t* base;
    uint64_t size;
    bool ok = true;

    bool span(const ages_ab_span& s, uint64_t elem, uint32_t align)
    {
        const bool good = s.count == 0 || (s.offset % align == 0 && s.offset <= size && s.count <= (size - s.offset) / elem);
        ok = ok && good;
        return good;
    }
    template <class T>
    const T* at(const ages_ab_span& s, uint32_t align)
    {
        return span(s, sizeof(T), align) && s.count ? reinterpret_cast<const T*>(base + s.offset) : nullptr;
    }
    uint32_t n(const ages_ab_span& s) const { return ok ? s.count : 0; }
    void require(bool v) { ok = ok && v; }
    void ids32(const ages_ab_span& s) { span(s, 4, 4); }
    void ids64(const ages_ab_span& s) { span(s, 8, 8); }
    void query(const ages_ab_span& s)
    {
        if (span(s, 1, 4) && s.count) require(tags::query_validate(base + s.offset, s.count) == AGES_OK);
    }
    void reqs(const ages_ab_tag_reqs& r)
    {
        ids32(r.require);
        ids32(r.ignore);
        query(r.query);
    }
    void scalable(const ages_ab_scalable& s) { require(finite_value(s.value)); }
    void conditionals(const ages_ab_span& s)
    {
        const ages_ab_conditional_effect* c = at<ages_ab_conditional_effect>(s, 8);
        for (uint32_t i = 0; c && i < s.count && ok; ++i) {
            require(c[i].effect != 0);
            require(c[i].removal_policy >= 0 && c[i].removal_policy <= AGES_AB_GRANTED_EFFECT_REMOVE_ON_END);
            ids32(c[i].required_source_tags);
        }
    }
    void queries(const ages_ab_span& s)
    {
        const ages_ab_effect_query* q = at<ages_ab_effect_query>(s, 8);
        for (uint32_t i = 0; q && i < s.count && ok; ++i) {
            query(q[i].owning_tag_query);
            query(q[i].effect_tag_query);
            query(q[i].source_tag_query);
            query(q[i].source_aggregate_tag_query);
        }
    }
};

bool in_range(int32_t v, int32_t last) { return v >= 0 && v <= last; }

void check_effect(Check& c)
{
    c.require(c.size >= sizeof(ages_ab_effect_def));
    if (!c.ok) return;
    const ages_ab_effect_def& d = *reinterpret_cast<const ages_ab_effect_def*>(c.base);
    c.require(d.header.version == AGES_AB_EFFECT_VERSION);
    c.require(in_range(d.duration_policy, AGES_AB_DURATION_HAS) && !(d.flags & ~0x7Fu));
    c.require(in_range(d.period_inhibition_policy, AGES_AB_PERIOD_INHIBIT_EXECUTE_AND_RESET));
    c.require(in_range(d.stacking_type, AGES_AB_STACK_BY_TARGET));
    c.require(in_range(d.stack_duration_policy, AGES_AB_STACK_DURATION_EXTEND));
    c.require(in_range(d.stack_period_policy, AGES_AB_STACK_PERIOD_NEVER_RESET));
    c.require(in_range(d.stack_expiration_policy, AGES_AB_STACK_EXPIRE_REFRESH));
    c.require(in_range(d.cancel_abilities_mode, AGES_AB_CANCEL_ON_EXECUTION));
    c.scalable(d.period);
    c.scalable(d.chance_to_apply);

    const ages_ab_magnitude* mags = c.at<ages_ab_magnitude>(d.magnitudes, 8);
    c.require(d.magnitudes.count <= 256);
    for (uint32_t i = 0; mags && i < d.magnitudes.count && c.ok; ++i) {
        const ages_ab_magnitude& m = mags[i];
        c.require(in_range(m.kind, AGES_AB_MAG_SET_BY_CALLER) && !(m.flags & ~AGES_AB_MAGF_SNAPSHOT));
        c.scalable(m.scalable);
        c.scalable(m.coefficient);
        c.scalable(m.pre_add);
        c.scalable(m.post_add);
        c.ids32(m.source_tag_filter);
        c.ids32(m.target_tag_filter);
        if (m.kind == AGES_AB_MAG_ATTRIBUTE) {
            c.require(m.attribute != 0 && in_range(m.capture_source, AGES_AB_CAPTURE_TARGET));
            c.require(in_range(m.attr_calc, AGES_AB_ATTRCALC_UP_TO_CHANNEL));
            c.require(in_range(m.final_channel, AGES_AB_CHANNEL_COUNT - 1));
        }
        if (m.kind == AGES_AB_MAG_CUSTOM) c.require(m.calc != 0);
        if (m.kind == AGES_AB_MAG_SET_BY_CALLER) c.require(m.set_by_caller_tag != 0);
    }
    if (d.duration_policy == AGES_AB_DURATION_HAS) c.require(d.duration_magnitude < d.magnitudes.count);
    c.require(d.max_duration_magnitude == AGES_AB_INDEX_NONE || d.max_duration_magnitude < d.magnitudes.count);

    const ages_ab_modifier* mods = c.at<ages_ab_modifier>(d.modifiers, 4);
    c.require(d.modifiers.count <= 256);
    for (uint32_t i = 0; mods && i < d.modifiers.count && c.ok; ++i) {
        const ages_ab_modifier& m = mods[i];
        c.require(m.attribute != 0 && in_range(m.op, AGES_AB_MOD_OP_COUNT - 1));
        c.require(in_range(m.channel, AGES_AB_CHANNEL_COUNT - 1) && m.magnitude < d.magnitudes.count);
        c.reqs(m.source_tags);
        c.reqs(m.target_tags);
    }
    const ages_ab_execution* execs = c.at<ages_ab_execution>(d.executions, 8);
    c.require(d.executions.count <= 64);
    for (uint32_t i = 0; execs && i < d.executions.count && c.ok; ++i) {
        c.require(execs[i].calc != 0);
        c.conditionals(execs[i].conditional_effects);
    }
    const ages_ab_effect_cue* cues = c.at<ages_ab_effect_cue>(d.cues, 4);
    for (uint32_t i = 0; cues && i < d.cues.count && c.ok; ++i) {
        c.ids32(cues[i].tags);
        c.require(finite_value(cues[i].min_level) && finite_value(cues[i].max_level));
    }
    c.ids64(d.overflow_effects);
    c.ids32(d.asset_tags);
    c.ids32(d.granted_tags);
    c.ids32(d.blocked_ability_tags);
    c.ids32(d.cancel_with_tags);
    c.ids32(d.cancel_without_tags);
    c.reqs(d.application_reqs);
    c.reqs(d.ongoing_reqs);
    c.reqs(d.removal_reqs);
    c.queries(d.immunity_queries);
    c.queries(d.remove_other_queries);
    c.conditionals(d.on_application_effects);
    c.ids64(d.on_complete_always);
    c.ids64(d.on_complete_normal);
    c.ids64(d.on_complete_prematurely);
    const ages_ab_granted_ability* grants = c.at<ages_ab_granted_ability>(d.granted_abilities, 8);
    for (uint32_t i = 0; grants && i < d.granted_abilities.count && c.ok; ++i) {
        c.require(grants[i].ability != 0);
        c.require(in_range(grants[i].removal_policy, AGES_AB_GRANTED_ABILITY_DO_NOTHING));
        c.scalable(grants[i].level);
    }
    c.ids64(d.custom_can_apply);
    c.require(d.custom_can_apply.count <= 16);
}

void check_ability(Check& c)
{
    c.require(c.size >= sizeof(ages_ab_ability_def));
    if (!c.ok) return;
    const ages_ab_ability_def& d = *reinterpret_cast<const ages_ab_ability_def*>(c.base);
    c.require(d.header.version == AGES_AB_ABILITY_VERSION);
    c.require(d.instancing == AGES_AB_INSTANCE_PER_ACTOR || d.instancing == AGES_AB_INSTANCE_PER_EXECUTION);
    c.require(in_range(d.net_execution, AGES_AB_NETEXEC_SERVER_ONLY) && in_range(d.net_security, AGES_AB_NETSEC_SERVER_ONLY));
    c.require(in_range(d.replication, AGES_AB_REPLICATE_YES) && !(d.flags & ~0x1Fu));
    c.require(finite_value(d.auto_end_delay));
    const ages_ab_span* lists[] = {&d.asset_tags,           &d.cancel_abilities_with_tags, &d.block_abilities_with_tags,
                                   &d.activation_owned_tags, &d.activation_required_tags,  &d.activation_blocked_tags,
                                   &d.source_required_tags,  &d.source_blocked_tags,       &d.target_required_tags,
                                   &d.target_blocked_tags};
    for (const ages_ab_span* s : lists) c.ids32(*s);
    const ages_ab_trigger* triggers = c.at<ages_ab_trigger>(d.triggers, 4);
    for (uint32_t i = 0; triggers && i < d.triggers.count && c.ok; ++i)
        c.require(in_range(triggers[i].source, AGES_AB_TRIGGER_OWNED_TAG_PRESENT));
    const ages_ab_ability_effect* effects = c.at<ages_ab_ability_effect>(d.on_activate_effects, 8);
    for (uint32_t i = 0; effects && i < d.on_activate_effects.count && c.ok; ++i)
        c.require(effects[i].effect != 0 && in_range(effects[i].target, AGES_AB_TARGET_EVENT_INSTIGATOR));
}

/* ---- linking -------------------------------------------------------------- */
struct Linker {
    const LinkEnv& env;
    const Asset& asset;
    const uint8_t* blob;
    bool ok = true;

    void fail(const char* what, uint64_t value)
    {
        logf(*env.ctx, AGES_LOG_ERROR, "link: asset %llu: %s %llu",
             static_cast<unsigned long long>(asset.id), what, static_cast<unsigned long long>(value));
        ok = false;
    }
    template <class T>
    const T* at(const ages_ab_span& s) const
    {
        return reinterpret_cast<const T*>(blob + s.offset);
    }
    void tags_known(const ages_ab_span& s)
    {
        if (!env.dict || !env.dict->loaded()) return;
        const uint32_t* t = at<uint32_t>(s);
        for (uint32_t i = 0; i < s.count; ++i)
            if (!env.dict->contains(t[i]))
                logf(*env.ctx, AGES_LOG_WARN, "link: asset %llu: tag #%08x is not in the dictionary",
                     static_cast<unsigned long long>(asset.id), t[i]);
    }
    void reqs_tags(const ages_ab_tag_reqs& r)
    {
        tags_known(r.require);
        tags_known(r.ignore);
    }
    void curve(const ages_ab_scalable& s)
    {
        if (s.curve_row && !env.has_curve_row(env, s.curve_row)) fail("missing curve row", s.curve_row);
    }
    const uint8_t* ref(uint64_t id, int32_t kind)
    {
        const uint8_t* p = env.lookup(env, id, kind);
        if (!p) fail("missing asset", id);
        return p;
    }
    void refs(const ages_ab_span& s, int32_t kind)
    {
        const uint64_t* ids = at<uint64_t>(s);
        for (uint32_t i = 0; i < s.count; ++i) ref(ids[i], kind);
    }
    void conditionals(const ages_ab_span& s)
    {
        const ages_ab_conditional_effect* c = at<ages_ab_conditional_effect>(s);
        for (uint32_t i = 0; i < s.count; ++i) {
            ref(c[i].effect, AGES_AB_ASSET_EFFECT);
            tags_known(c[i].required_source_tags);
        }
    }
    void attribute(uint32_t id)
    {
        if (!env.has_attribute(env, id)) fail("attribute in no schema", id);
    }
    void add_slot(LinkedEffect& out, const CaptureSlot& s)
    {
        if (!out.slots.push(s)) ok = false;
        if (!s.snapshot) (s.source == AGES_AB_CAPTURE_SOURCE ? out.live_source : out.live_target) = true;
    }
    // Resolve a calc program of the wanted purpose and append its captures.
    CalcUse calc_use(LinkedEffect& out, uint64_t id, int32_t purpose)
    {
        CalcUse use = {0, out.slots.size(), 0};
        const uint8_t* p = ref(id, AGES_AB_ASSET_CALC);
        if (!p) return use;
        const ages_ab_calc_program& program = *reinterpret_cast<const ages_ab_calc_program*>(p);
        if (program.purpose != purpose) {
            fail("calc program has the wrong purpose", id);
            return use;
        }
        if (program.flags & AGES_AB_CALC_NATIVE) {
            bool bound = false;
            for (const NativeCalc& n : env.ctx->natives) bound |= n.id == id;
            if (!bound) fail("native calc is not bound", id);
        }
        if (purpose != AGES_AB_CALC_CAN_APPLY && calc_needs_main(p)) out.needs_main = true;
        const ages_ab_calc_capture* caps = reinterpret_cast<const ages_ab_calc_capture*>(p + program.captures.offset);
        for (uint32_t i = 0; i < program.captures.count; ++i) {
            attribute(caps[i].attribute);
            CaptureSlot s = {};
            s.attribute = caps[i].attribute;
            s.source = caps[i].source;
            s.attr_calc = caps[i].attr_calc;
            s.snapshot = caps[i].flags & AGES_AB_CALC_CAPTURE_SNAPSHOT;
            add_slot(out, s);
        }
        use.calc = id;
        use.count = program.captures.count;
        return use;
    }

    void effect(LinkedEffect& out)
    {
        const ages_ab_effect_def& d = *reinterpret_cast<const ages_ab_effect_def*>(blob);
        curve(d.period);
        curve(d.chance_to_apply);
        const ages_ab_magnitude* mags = at<ages_ab_magnitude>(d.magnitudes);
        for (uint32_t i = 0; i < d.magnitudes.count; ++i) {
            const ages_ab_magnitude& m = mags[i];
            curve(m.scalable);
            curve(m.coefficient);
            curve(m.pre_add);
            curve(m.post_add);
            if (m.lookup_curve_row && !env.has_curve_row(env, m.lookup_curve_row))
                fail("missing curve row", m.lookup_curve_row);
            tags_known(m.source_tag_filter);
            tags_known(m.target_tag_filter);
            CalcUse use = {0, out.slots.size(), 0};
            if (m.kind == AGES_AB_MAG_ATTRIBUTE) {
                attribute(m.attribute);
                CaptureSlot s = {};
                s.attribute = m.attribute;
                s.source = m.capture_source;
                s.attr_calc = m.attr_calc;
                s.final_channel = m.final_channel;
                s.snapshot = m.flags & AGES_AB_MAGF_SNAPSHOT;
                s.source_filter = at<uint32_t>(m.source_tag_filter);
                s.source_filter_count = m.source_tag_filter.count;
                s.target_filter = at<uint32_t>(m.target_tag_filter);
                s.target_filter_count = m.target_tag_filter.count;
                add_slot(out, s);
                use.count = 1;
            } else if (m.kind == AGES_AB_MAG_CUSTOM) {
                use = calc_use(out, m.calc, AGES_AB_CALC_MAGNITUDE);
            }
            if (!out.mags.push(use)) ok = false;
        }
        const ages_ab_modifier* mods = at<ages_ab_modifier>(d.modifiers);
        for (uint32_t i = 0; i < d.modifiers.count; ++i) {
            attribute(mods[i].attribute);
            reqs_tags(mods[i].source_tags);
            reqs_tags(mods[i].target_tags);
        }
        const ages_ab_execution* execs = at<ages_ab_execution>(d.executions);
        for (uint32_t i = 0; i < d.executions.count; ++i) {
            if (!out.execs.push(calc_use(out, execs[i].calc, AGES_AB_CALC_EXECUTION))) ok = false;
            conditionals(execs[i].conditional_effects);
        }
        const uint64_t* can = at<uint64_t>(d.custom_can_apply);
        for (uint32_t i = 0; i < d.custom_can_apply.count; ++i)
            if (!out.can_apply.push(calc_use(out, can[i], AGES_AB_CALC_CAN_APPLY))) ok = false;
        const ages_ab_effect_cue* cues = at<ages_ab_effect_cue>(d.cues);
        for (uint32_t i = 0; i < d.cues.count; ++i) tags_known(cues[i].tags);
        tags_known(d.asset_tags);
        tags_known(d.granted_tags);
        tags_known(d.blocked_ability_tags);
        tags_known(d.cancel_with_tags);
        tags_known(d.cancel_without_tags);
        reqs_tags(d.application_reqs);
        reqs_tags(d.ongoing_reqs);
        reqs_tags(d.removal_reqs);
        refs(d.overflow_effects, AGES_AB_ASSET_EFFECT);
        conditionals(d.on_application_effects);
        refs(d.on_complete_always, AGES_AB_ASSET_EFFECT);
        refs(d.on_complete_normal, AGES_AB_ASSET_EFFECT);
        refs(d.on_complete_prematurely, AGES_AB_ASSET_EFFECT);
        const ages_ab_span* queries[] = {&d.immunity_queries, &d.remove_other_queries};
        for (const ages_ab_span* s : queries) {
            const ages_ab_effect_query* q = at<ages_ab_effect_query>(*s);
            for (uint32_t i = 0; i < s->count; ++i) {
                if (q[i].effect_def) ref(q[i].effect_def, AGES_AB_ASSET_EFFECT);
                if (q[i].modifying_attribute) attribute(q[i].modifying_attribute);
            }
        }
        const ages_ab_granted_ability* grants = at<ages_ab_granted_ability>(d.granted_abilities);
        for (uint32_t i = 0; i < d.granted_abilities.count; ++i) {
            ref(grants[i].ability, AGES_AB_ASSET_ABILITY);
            curve(grants[i].level);
        }
    }

    void ability()
    {
        const ages_ab_ability_def& d = *reinterpret_cast<const ages_ab_ability_def*>(blob);
        if (d.cost_effect) ref(d.cost_effect, AGES_AB_ASSET_EFFECT);
        if (d.cooldown_effect) ref(d.cooldown_effect, AGES_AB_ASSET_EFFECT);
        const ages_ab_ability_effect* effects = at<ages_ab_ability_effect>(d.on_activate_effects);
        for (uint32_t i = 0; i < d.on_activate_effects.count; ++i) ref(effects[i].effect, AGES_AB_ASSET_EFFECT);
        tags_known(d.asset_tags);
        tags_known(d.activation_owned_tags);
        tags_known(d.activation_required_tags);
        tags_known(d.activation_blocked_tags);
    }
};

}  // namespace

ages_result def_validate(Host host, int32_t kind, const void* blob, uint64_t size)
{
    Check c{host, static_cast<const uint8_t*>(blob), size};
    if (kind == AGES_AB_ASSET_EFFECT) check_effect(c);
    else if (kind == AGES_AB_ASSET_ABILITY) check_ability(c);
    else return AGES_ERR_INVALID_ARG;
    return c.ok ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

bool def_link(const LinkEnv& env, const Asset& asset, const uint8_t* blob, void** out_linked)
{
    *out_linked = nullptr;
    Linker l{env, asset, blob};
    if (asset.kind == AGES_AB_ASSET_ABILITY) {
        l.ability();
        return l.ok;
    }
    Host host = env.ctx->host;
    LinkedEffect* out = host.create<LinkedEffect>(host);
    if (!out) return false;
    l.effect(*out);
    if (!l.ok) {
        def_link_free(host, asset.kind, out);
        return false;
    }
    *out_linked = out;
    return true;
}

void def_link_free(Host host, int32_t kind, void* linked)
{
    if (!linked || kind != AGES_AB_ASSET_EFFECT) return;
    host.destroy(static_cast<LinkedEffect*>(linked));
}

}  // namespace ab
}  // namespace ages
