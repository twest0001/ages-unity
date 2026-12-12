// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/GameplayEffectTypes.cpp (FGameplayTagRequirements::RequirementsMet)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

#include "tag_reqs.hpp"

namespace ages {
namespace ab {

bool reqs_met(const Asset& a, const ages_ab_tag_reqs& r, tags::Span explicit_tags, tags::Span expanded_tags)
{
    if (!tags::has_all(expanded_tags, tag_span(a, r.require))) return false;
    if (tags::has_any(expanded_tags, tag_span(a, r.ignore))) return false;
    const void* query = query_at(a, r.query);
    return !query || tags::query_is_empty(query) || tags::query_eval(query, explicit_tags, expanded_tags);
}

}  // namespace ab
}  // namespace ages
