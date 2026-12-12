// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Public/GameplayEffect.h (FActiveGameplayEffectsContainer, FGameplayEffectSpec)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

// Shared by active_effects.cpp, stacking.cpp, effect_query.cpp and effects_state.cpp.
#ifndef AGES_AB_EPIC_EFFECTS_INTERNAL_HPP
#define AGES_AB_EPIC_EFFECTS_INTERNAL_HPP

#include "aggregator.hpp"
#include "src/iface_abilities.hpp"
#include "src/iface_cues.hpp"
#include "src/iface_net.hpp"
#include "tag_reqs.hpp"

namespace ages {
namespace ab {

inline constexpr uint32_t kEffectExpiring = 128u;  // expiry queued for frame_end
inline constexpr int32_t kDeferGrants = 4;         // a = effect: grant its abilities
inline constexpr double kTimeTolerance = 1e-4;

inline double now_of(const World& w) { return w.in_frame ? w.frame_time : w.time; }

// A small tag set with its parents, built on the stack for queries and calcs.
struct TagList {
    static constexpr uint32_t kMax = 48, kMaxExpanded = 128;
    uint32_t ids[kMax];
    uint32_t expanded[kMaxExpanded];
    uint32_t n = 0, ne = 0;
    void add(const uint32_t* tags, uint32_t count);  // keeps ids sorted and unique
    void expand(const tags::Dictionary&);            // call after the last add
    tags::Span explicit_span() const { return tags::Span{ids, n}; }
    tags::Span expanded_span() const { return tags::Span{expanded, ne}; }
};
void asset_tags_of(const ActiveEffect&, TagList&);    // definition asset tags + dynamic ones
void granted_tags_of(const ActiveEffect&, TagList&);  // definition granted tags + dynamic ones

float read_magnitude(World&, ActiveEffect&, uint32_t index);
float capture_value(const Actor&, const ActiveEffect&, const CaptureSlot&);
// Re-read non-snapshot captures (only the target's own inside RANGE) and recompute magnitudes.
void effect_recompute(World&, ActiveEffect&, Actor& target);
CalcInput calc_input(World&, ActiveEffect&, Actor& target, const CalcUse&, TagList& spec_tags);
// Fill a spec from its parts: captured tags, captures, magnitudes.
bool effect_capture(World&, ActiveEffect&, const Asset& def, const ages_ab_effect_spec&, const Actor* source,
                    Actor& target, const ActiveEffect* copy_tags_from);

// Attribute mods, tags, cues, blocked tags and grants of a duration effect.
// `rebuild` (load, relink) restores only mods and effect tags, with no events.
void effect_activate(World&, Actor&, ActiveEffect&, bool rebuild);
void effect_deactivate(World&, Actor&, ActiveEffect&);
void effect_update_mods(World&, Actor&, ActiveEffect&);
// Apply an instant effect, or one period of a periodic one, to base values.
void effect_execute(World&, Actor&, ActiveEffect&, bool periodic);
void effect_periodic_execute(World&, Actor&, ActiveEffect&);  // defers to MAIN if needed
void effect_cue_events(World&, Actor&, ActiveEffect&, int32_t cue_event);
// A spec for an effect applied on behalf of another (conditional, overflow, on complete).
ages_ab_effect_spec effect_linked_spec(const ActiveEffect& from, uint64_t def, bool copy_set_by_caller);
void effect_apply_conditionals(World&, Actor&, ActiveEffect&, const ages_ab_span&, uint64_t parent);
void effect_apply_list(World&, Actor&, ActiveEffect&, const ages_ab_span&);  // uint64 effect ids
void effect_add_dependent(World&, ActiveEffect&);
float effect_duration(World&, ActiveEffect&, float carry);  // floor, max clamp
void effect_reset_period(ActiveEffect&, double now);
void effect_emit(World&, Actor&, const ActiveEffect&, int32_t kind, int32_t i0, int32_t i1, float f0, float f1);

// stacking.cpp
ActiveEffect* stacking_find(Actor&, const Asset& def, const ages_ab_effect_spec&);
// The overflow rules; false if the application is denied.
bool stacking_overflow(World&, Actor&, ActiveEffect& incoming, uint64_t existing, int32_t old_count);
ages_ab_apply_result stacking_apply(World&, Actor&, ActiveEffect& existing, ActiveEffect& incoming);

void add_mods(World&, Actor&, ActiveEffect&);  // none for periodic effects
void effect_tags(World&, Actor&, ActiveEffect&, int32_t delta);  // granted and blocked-ability tags
void effect_cues_attach(World&, Actor&, ActiveEffect&);
void effect_cues_detach(World&, Actor&, ActiveEffect&);
ActiveEffect* effect_temp(World&);  // a scratch spec; release in reverse order
inline void effect_temp_release(World& w) { --w.temps_used; }
ActiveEffect* effect_store_new(World&);  // allocate a handle and slot; null when out of memory

// effect_query.cpp
bool effect_query_matches(World&, const Asset& owner, const ages_ab_effect_query&, const ActiveEffect&);

}  // namespace ab
}  // namespace ages

#endif
