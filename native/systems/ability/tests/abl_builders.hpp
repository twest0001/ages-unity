// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Cooks schema, effect and ability asset blobs for the ability tests and for the
// hero_arena scenario. Test code only: it may use the C++ standard library.
#pragma once

#include <stdint.h>
#include <string.h>

#include <initializer_list>
#include <vector>

#include "ages/ages_ability.h"
#include "ages/epic/ages_ability_defs.h"

namespace abl {

typedef std::vector<uint8_t> Bytes;
typedef std::vector<uint32_t> Tags;

// One asset under construction: the fixed struct first, arrays behind it.
class Blob {
public:
    explicit Blob(size_t struct_size) : bytes_(struct_size, 0) {}

    template <class T>
    ages_ab_span add(const T* items, size_t count)
    {
        ages_ab_span span = {0, 0};
        if (!count) return span;
        bytes_.resize((bytes_.size() + 7) & ~size_t(7));
        span.offset = uint32_t(bytes_.size());
        span.count = uint32_t(count);
        const uint8_t* p = reinterpret_cast<const uint8_t*>(items);
        bytes_.insert(bytes_.end(), p, p + count * sizeof(T));
        return span;
    }
    template <class T>
    ages_ab_span add(const std::vector<T>& v)
    {
        return add(v.data(), v.size());
    }

    // Copies `value` over the front, filling in its header.
    template <class T>
    Bytes finish(T value, int32_t kind, uint32_t version, uint64_t id)
    {
        bytes_.resize((bytes_.size() + 7) & ~size_t(7));
        value.header.magic = AGES_AB_ASSET_MAGIC;
        value.header.kind = kind;
        value.header.version = version;
        value.header.flags = 0;
        value.header.id = id;
        value.header.total_size = bytes_.size();
        memcpy(bytes_.data(), &value, sizeof(T));
        return bytes_;
    }

private:
    Bytes bytes_;
};

inline ages_ab_scalable scalable(float value)
{
    ages_ab_scalable s = {value, 0};
    return s;
}

inline ages_tag_set tag_set(std::initializer_list<uint32_t> ids)
{
    ages_tag_set s;
    memset(&s, 0, sizeof s);
    for (uint32_t id : ids)
        if (s.count < AGES_TAG_SET_MAX) s.ids[s.count++] = id;
    return s;
}

/* ---- schema ---------------------------------------------------------------- */

inline ages_ab_attr_def attr(uint32_t id, float value, uint32_t flags = 0)
{
    ages_ab_attr_def a;
    memset(&a, 0, sizeof a);
    a.id = id;
    a.flags = flags;
    a.default_value = scalable(value);
    return a;
}

// Attribute clamped to [0, other attribute].
inline ages_ab_attr_def attr_capped(uint32_t id, float value, uint32_t max_attribute)
{
    ages_ab_attr_def a = attr(id, value);
    a.min_kind = AGES_AB_BOUND_CONST;
    a.max_kind = AGES_AB_BOUND_ATTRIBUTE;
    a.max_attribute = max_attribute;
    return a;
}

inline Bytes schema(uint64_t id, const std::vector<ages_ab_attr_def>& attributes,
                    const std::vector<ages_ab_meta_rule>& meta_rules = std::vector<ages_ab_meta_rule>())
{
    Blob blob(sizeof(ages_ab_schema));
    ages_ab_schema s;
    memset(&s, 0, sizeof s);
    s.attributes = blob.add(attributes);
    s.meta_rules = blob.add(meta_rules);
    return blob.finish(s, AGES_AB_ASSET_SCHEMA, AGES_AB_SCHEMA_VERSION, id);
}

/* ---- effects --------------------------------------------------------------- */

struct Effect {
    ages_ab_effect_def def;
    std::vector<ages_ab_magnitude> magnitudes;
    std::vector<ages_ab_modifier> modifiers;
    Tags asset, granted, blocked_abilities, cancel_with, cancel_without;
    Tags ongoing_require, ongoing_ignore, application_require, application_ignore;
    std::vector<ages_ab_granted_ability> abilities;
    struct Cue {
        uint32_t tag;
        uint32_t magnitude_attribute;
    };
    std::vector<Cue> cues;
    uint64_t id;

    explicit Effect(uint64_t asset_id) : id(asset_id)
    {
        memset(&def, 0, sizeof def);
        def.duration_policy = AGES_AB_DURATION_INSTANT;
        def.flags = AGES_AB_EFF_FACTOR_IN_STACK_COUNT;
        def.max_duration_magnitude = AGES_AB_INDEX_NONE;
        def.chance_to_apply = scalable(1.0f);
    }

    uint32_t constant(float value)
    {
        ages_ab_magnitude m;
        memset(&m, 0, sizeof m);
        m.kind = AGES_AB_MAG_SCALABLE;
        m.scalable = scalable(value);
        magnitudes.push_back(m);
        return uint32_t(magnitudes.size() - 1);
    }
    Effect& infinite()
    {
        def.duration_policy = AGES_AB_DURATION_INFINITE;
        return *this;
    }
    Effect& lasts(float seconds)
    {
        def.duration_policy = AGES_AB_DURATION_HAS;
        def.duration_magnitude = constant(seconds);
        return *this;
    }
    Effect& period(float seconds, bool on_application = false)
    {
        def.period = scalable(seconds);
        if (on_application) def.flags |= AGES_AB_EFF_EXECUTE_PERIOD_ON_APPLICATION;
        return *this;
    }
    Effect& mod(uint32_t attribute, int32_t op, float value)
    {
        ages_ab_modifier m;
        memset(&m, 0, sizeof m);
        m.attribute = attribute;
        m.op = op;
        m.magnitude = constant(value);
        modifiers.push_back(m);
        return *this;
    }
    Effect& add(uint32_t attribute, float value) { return mod(attribute, AGES_AB_MOD_ADD_BASE, value); }
    Effect& stack(int32_t type, int32_t limit)
    {
        def.stacking_type = type;
        def.stack_limit = limit;
        return *this;
    }
    Effect& cue(uint32_t tag, uint32_t magnitude_attribute = 0)
    {
        cues.push_back(Cue{tag, magnitude_attribute});
        return *this;
    }
    Effect& tag_asset(uint32_t tag) { asset.push_back(tag); return *this; }
    Effect& grant_tag(uint32_t tag) { granted.push_back(tag); return *this; }
    Effect& grant_ability(uint64_t ability, int32_t removal_policy, int32_t input_id = -1)
    {
        ages_ab_granted_ability g;
        memset(&g, 0, sizeof g);
        g.ability = ability;
        g.level = scalable(1.0f);
        g.input_id = input_id;
        g.removal_policy = removal_policy;
        abilities.push_back(g);
        return *this;
    }

    Bytes build() const
    {
        Blob blob(sizeof(ages_ab_effect_def));
        ages_ab_effect_def d = def;
        d.magnitudes = blob.add(magnitudes);
        d.modifiers = blob.add(modifiers);
        std::vector<ages_ab_effect_cue> cooked;
        for (const Cue& c : cues) {
            ages_ab_effect_cue e;
            memset(&e, 0, sizeof e);
            e.tags = blob.add(&c.tag, 1);
            e.max_level = 1.0f;
            e.magnitude_attribute = c.magnitude_attribute;
            cooked.push_back(e);
        }
        d.cues = blob.add(cooked);
        d.asset_tags = blob.add(asset);
        d.granted_tags = blob.add(granted);
        d.blocked_ability_tags = blob.add(blocked_abilities);
        d.cancel_with_tags = blob.add(cancel_with);
        d.cancel_without_tags = blob.add(cancel_without);
        d.application_reqs.require = blob.add(application_require);
        d.application_reqs.ignore = blob.add(application_ignore);
        d.ongoing_reqs.require = blob.add(ongoing_require);
        d.ongoing_reqs.ignore = blob.add(ongoing_ignore);
        d.granted_abilities = blob.add(abilities);
        return blob.finish(d, AGES_AB_ASSET_EFFECT, AGES_AB_EFFECT_VERSION, id);
    }
};

/* ---- abilities -------------------------------------------------------------- */

struct Ability {
    ages_ab_ability_def def;
    Tags asset, cancel_with, block_with, owned, required, blocked;
    Tags source_required, source_blocked, target_required, target_blocked;
    std::vector<ages_ab_trigger> triggers;
    std::vector<ages_ab_ability_effect> effects;
    uint64_t id;

    explicit Ability(uint64_t asset_id) : id(asset_id)
    {
        memset(&def, 0, sizeof def);
        def.instancing = AGES_AB_INSTANCE_PER_ACTOR;
        def.net_execution = AGES_AB_NETEXEC_LOCAL_PREDICTED;
    }
    Ability& flags(uint32_t f) { def.flags |= f; return *this; }
    Ability& per_execution() { def.instancing = AGES_AB_INSTANCE_PER_EXECUTION; return *this; }
    Ability& net(int32_t policy) { def.net_execution = policy; return *this; }
    Ability& cost(uint64_t effect) { def.cost_effect = effect; return *this; }
    Ability& cooldown(uint64_t effect) { def.cooldown_effect = effect; return *this; }
    Ability& auto_end(float delay)
    {
        def.flags |= AGES_AB_ABL_AUTO_END;
        def.auto_end_delay = delay;
        return *this;
    }
    Ability& effect(uint64_t asset_effect, int32_t target = AGES_AB_TARGET_SELF)
    {
        ages_ab_ability_effect e;
        memset(&e, 0, sizeof e);
        e.effect = asset_effect;
        e.target = target;
        effects.push_back(e);
        return *this;
    }
    Ability& trigger(uint32_t tag, int32_t source)
    {
        ages_ab_trigger t = {tag, source};
        triggers.push_back(t);
        return *this;
    }

    Bytes build() const
    {
        Blob blob(sizeof(ages_ab_ability_def));
        ages_ab_ability_def d = def;
        d.asset_tags = blob.add(asset);
        d.cancel_abilities_with_tags = blob.add(cancel_with);
        d.block_abilities_with_tags = blob.add(block_with);
        d.activation_owned_tags = blob.add(owned);
        d.activation_required_tags = blob.add(required);
        d.activation_blocked_tags = blob.add(blocked);
        d.source_required_tags = blob.add(source_required);
        d.source_blocked_tags = blob.add(source_blocked);
        d.target_required_tags = blob.add(target_required);
        d.target_blocked_tags = blob.add(target_blocked);
        d.triggers = blob.add(triggers);
        d.on_activate_effects = blob.add(effects);
        return blob.finish(d, AGES_AB_ASSET_ABILITY, AGES_AB_ABILITY_VERSION, id);
    }
};

}  // namespace abl
