// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/Tests/GameplayEffectTests.cpp (AddModifier and effect setup helpers);
//           Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Public/GameplayEffect.h (UGameplayEffect defaults)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ages/epic/ages_ability_defs.h"
#include "systems/ability/tests/ab_support.hpp"

namespace abt {

struct Effect {
    ages_ab_effect_def def = {};
    std::vector<ages_ab_magnitude> magnitudes;
    std::vector<ages_ab_modifier> modifiers;
    std::vector<ages_ab_effect_cue> cues;
    std::vector<uint32_t> cue_tags, asset_tags, granted, ongoing_ignore, removal_require, application_require;
    std::vector<uint64_t> overflow;
    std::vector<ages_ab_effect_query> immunity;

    Effect()
    {
        def.flags = AGES_AB_EFF_FACTOR_IN_STACK_COUNT;
        def.max_duration_magnitude = AGES_AB_INDEX_NONE;
        def.chance_to_apply.value = 1.0f;
    }
    uint32_t magnitude(float value)
    {
        ages_ab_magnitude m = {};
        m.kind = AGES_AB_MAG_SCALABLE;
        m.scalable.value = value;
        magnitudes.push_back(m);
        return uint32_t(magnitudes.size() - 1);
    }
    Effect& mod(const char* attribute, int32_t op, float value, int32_t channel = 0)
    {
        ages_ab_modifier m = {};
        m.attribute = id(attribute);
        m.op = op;
        m.channel = channel;
        m.magnitude = magnitude(value);
        modifiers.push_back(m);
        return *this;
    }
    Effect& infinite()
    {
        def.duration_policy = AGES_AB_DURATION_INFINITE;
        return *this;
    }
    Effect& lasts(float seconds)
    {
        def.duration_policy = AGES_AB_DURATION_HAS;
        def.duration_magnitude = magnitude(seconds);
        return *this;
    }
    Effect& lasts_set_by_caller(const char* tag)
    {
        def.duration_policy = AGES_AB_DURATION_HAS;
        ages_ab_magnitude m = {};
        m.kind = AGES_AB_MAG_SET_BY_CALLER;
        m.set_by_caller_tag = tag_id(tag);
        magnitudes.push_back(m);
        def.duration_magnitude = uint32_t(magnitudes.size() - 1);
        return *this;
    }
    Effect& period(float seconds, bool on_application)
    {
        def.period.value = seconds;
        if (on_application) def.flags |= AGES_AB_EFF_EXECUTE_PERIOD_ON_APPLICATION;
        return *this;
    }
    Effect& stacks(int32_t type, int32_t limit, int32_t duration_policy = AGES_AB_STACK_DURATION_NEVER_REFRESH,
                   int32_t expiration = AGES_AB_STACK_EXPIRE_CLEAR_ALL)
    {
        def.stacking_type = type;
        def.stack_limit = limit;
        def.stack_duration_policy = duration_policy;
        def.stack_expiration_policy = expiration;
        return *this;
    }
    Effect& cue(const char* tag)
    {
        cue_tags.push_back(tag_id(tag));
        return *this;
    }
    Bytes build(uint64_t asset)
    {
        Tail t(sizeof def);
        def.magnitudes = t.add(magnitudes);
        def.modifiers = t.add(modifiers);
        if (!cue_tags.empty()) {
            ages_ab_effect_cue c = {};
            c.tags = t.add(cue_tags);
            cues = {c};
        }
        def.cues = t.add(cues);
        def.overflow_effects = t.add(overflow);
        def.asset_tags = t.add(asset_tags);
        def.granted_tags = t.add(granted);
        def.ongoing_reqs.ignore = t.add(ongoing_ignore);
        def.removal_reqs.require = t.add(removal_require);
        def.application_reqs.require = t.add(application_require);
        def.immunity_queries = t.add(immunity);
        return t.finish(def, AGES_AB_ASSET_EFFECT, AGES_AB_EFFECT_VERSION, asset);
    }
};

}  // namespace abt
