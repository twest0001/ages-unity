// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/
//           Private/Abilities/GameplayAbility.cpp, Public/Abilities/GameplayAbility.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
//
// The rules of one ability: tag requirements, cooldown, cost, commit.
#ifndef AGES_AB_EPIC_ABILITY_RULES_HPP
#define AGES_AB_EPIC_ABILITY_RULES_HPP

#include "abilities_iface.hpp"
#include "ages/epic/ages_ability_defs.h"

namespace ages {
namespace ab {

// A validated, linked definition blob.
inline const ages_ab_ability_def* ability_def(const Asset* asset)
{
    return reinterpret_cast<const ages_ab_ability_def*>(asset->blob);
}
template <class T>
const T* def_span(const void* def, ages_ab_span span)
{
    return reinterpret_cast<const T*>(static_cast<const uint8_t*>(def) + span.offset);
}
inline tags::Span def_tags(const void* def, ages_ab_span span)
{
    return tags::Span{def_span<uint32_t>(def, span), span.count};
}

// `tag` or one of its parents is in the list.
bool tag_matches_any(const tags::Dictionary&, uint32_t tag, tags::Span list);
// Any of the grant's asset tags (definition and dynamic) matches the list.
bool ability_tags_match_any(const World&, const Grant&, tags::Span list);

// DoesAbilitySatisfyTagRequirements. source/target may be null (not checked).
bool ability_tags_satisfied(const World&, const Actor&, const Grant&, const ages_tag_set* source,
                            const ages_tag_set* target, uint32_t* fail_tag);
// CheckCooldown. Fills remaining (-1 infinite, 0 none) and duration when asked.
bool ability_check_cooldown(World&, const Actor&, const Grant&, uint32_t* fail_tag, float* remaining, float* duration);
// CheckCost.
bool ability_check_cost(World&, const Actor&, const Grant&);
// Steps 1 to 5 of CanActivateAbility, in the original order. AGES_AB_ACT_*.
int32_t ability_can_activate(World&, Actor&, const Grant&, const ages_tag_set* source, const ages_tag_set* target,
                             uint32_t* fail_tag);
// Instancing: a per-actor ability that is active and cannot retrigger.
bool ability_blocked_active(const Grant&);

// The spec an ability applies an effect with (cost, cooldown, on-activate).
ages_ab_effect_spec ability_effect_spec(const Actor&, const Grant&, uint64_t effect, uint64_t activation);

}  // namespace ab
}  // namespace ages

#endif
