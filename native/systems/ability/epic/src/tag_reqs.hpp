// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/GameplayEffectTypes.cpp (FGameplayTagRequirements::RequirementsMet, IsEmpty)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

#ifndef AGES_AB_EPIC_TAG_REQS_HPP
#define AGES_AB_EPIC_TAG_REQS_HPP

#include "linked.hpp"

namespace ages {
namespace ab {

inline bool reqs_empty(const ages_ab_tag_reqs& r) { return !r.require.count && !r.ignore.count && !r.query.count; }

// All of require, none of ignore (parents count), and the query if present.
bool reqs_met(const Asset&, const ages_ab_tag_reqs&, tags::Span explicit_tags, tags::Span expanded_tags);

}  // namespace ab
}  // namespace ages

#endif
