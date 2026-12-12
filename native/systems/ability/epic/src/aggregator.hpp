// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Public/GameplayEffectAggregator.h (FAggregator, FAggregatorMod, FAggregatorModChannelContainer)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

#ifndef AGES_AB_EPIC_AGGREGATOR_HPP
#define AGES_AB_EPIC_AGGREGATOR_HPP

#include "linked.hpp"

namespace ages {
namespace ab {

// Which mods an evaluation counts, on top of each mod's own tag requirements.
struct EvalFilter {
    int32_t max_channel = AGES_AB_CHANNEL_COUNT - 1;
    tags::Span source;  // the mod's captured source tags must have all
    tags::Span target;  // the target's tags must have all
};

// The aggregator of a column is the actor's mods (Actor::mods) with that column,
// in the order they were added.
float aggregator_evaluate_filtered(const Actor&, uint32_t column, float base, const EvalFilter&);
bool aggregator_add(Actor&, const AggMod&);
// Remove every mod of an effect; marks the columns that changed.
void aggregator_remove_effect(Actor&, const ActiveEffect*);
float stacked_magnitude(float magnitude, int32_t stacks, int32_t op);

}  // namespace ab
}  // namespace ages

#endif
