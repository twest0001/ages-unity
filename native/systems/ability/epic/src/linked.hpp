// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Public/GameplayEffect.h
//           (UGameplayEffect, FGameplayEffectAttributeCaptureDefinition, FGameplayEffectCustomExecutionScopedModifierInfo)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

// Link data of an effect definition: the blob plus its capture slots.
#ifndef AGES_AB_EPIC_LINKED_HPP
#define AGES_AB_EPIC_LINKED_HPP

#include "ages/epic/ages_ability_defs.h"
#include "ages/epic/ages_tags_defs.h"
#include "src/iface_effects.hpp"
#include "src/runtime.hpp"

namespace ages {
namespace ab {

// One attribute value an effect reads (a capture definition with its options).
struct CaptureSlot {
    uint32_t attribute;
    int32_t source;  // AGES_AB_CAPTURE_*
    int32_t attr_calc;
    int32_t final_channel;
    uint32_t snapshot;
    const uint32_t* source_filter;
    uint32_t source_filter_count;
    const uint32_t* target_filter;
    uint32_t target_filter_count;
};

// A calc program used by the effect and the slots holding its captures.
struct CalcUse {
    uint64_t calc;  // calc program id; 0 for magnitudes that use none
    uint32_t begin, count;
};

struct LinkedEffect {
    explicit LinkedEffect(Host h)
        : slots(h, AGES_MEM_ASSET), mags(h, AGES_MEM_ASSET), execs(h, AGES_MEM_ASSET), can_apply(h, AGES_MEM_ASSET)
    {
    }
    Array<CaptureSlot> slots;
    Array<CalcUse> mags;       // per magnitude
    Array<CalcUse> execs;      // per execution
    Array<CalcUse> can_apply;  // per custom can-apply calc
    bool needs_main = false;   // a magnitude or execution calc is native or draws random numbers
    bool live_source = false;  // some non-snapshot slot reads the source
    bool live_target = false;
};

inline const ages_ab_effect_def& effect_def(const Asset& a)
{
    return *reinterpret_cast<const ages_ab_effect_def*>(a.blob);
}
inline const LinkedEffect& linked_effect(const Asset& a) { return *static_cast<const LinkedEffect*>(a.linked); }

// Elements of a span of a validated asset.
template <class T>
inline const T* span_at(const Asset& a, const ages_ab_span& s)
{
    return reinterpret_cast<const T*>(a.blob + s.offset);
}
inline tags::Span tag_span(const Asset& a, const ages_ab_span& s) { return tags::Span{span_at<uint32_t>(a, s), s.count}; }
inline const void* query_at(const Asset& a, const ages_ab_span& s) { return s.count ? a.blob + s.offset : nullptr; }

}  // namespace ab
}  // namespace ages

#endif
