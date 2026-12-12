// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapCacheManager.cpp
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapCacheManager.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Which cached pages a caster change invalidates, and when a caster is static.\nThe reference's primitives are casters here (handle index = primitive index).
#ifndef AGES_VSM_INVALIDATION_H
#define AGES_VSM_INVALIDATION_H

#include "epic/vsm_cache.h"
#include "epic/vsm_load_balancer.h"
#include "src/vsm_types.h"

namespace ages {
namespace vsm {

enum Cause : uint32_t {
    kCauseNone = 0,  // bookkeeping only
    kCauseRemoved,
    kCauseUpdated,
    kCauseAdded,
    kCauseDeform,
    kCauseRevealed,
};

// One caster of one phase, captured by invalidation_begin so that the RANGE
// calls read nothing a main-thread call can change.
struct InvalidationEvent {
    double center[3];
    float radius;
    uint32_t slot;
    uint32_t generation;
    uint32_t serial;
    uint32_t cause;
    uint32_t first_instance;
    uint32_t instance_count;
    uint32_t cached_as_dynamic;  // last frame's classification
    uint32_t casts;
    uint32_t removed;
    uint32_t marks_dynamic;
    uint32_t item_offset;  // into the phase's scratch
    uint32_t item_bound;
};

// A cache entry whose pages can be invalidated.
struct InvalidationTarget {
    double origin[3];
    double radius;  // <= 0: unbounded
    int32_t vsm_id;
    uint32_t map_count;
    uint32_t receiver_mask;
    uint32_t _pad;
};

Cause classify_caster(int32_t phase, const Caster& c);
// Whether the cause makes the caster cache as dynamic from this frame on.
bool marks_dynamic(Cause cause, const Caster& c);

// Entries with cached pages worth invalidating, in entry order. False = out of memory.
bool collect_targets(const EntryList& entries, Array<InvalidationTarget>* out);

// Work items of one event; `out` holds at least event.item_bound items.
uint32_t write_event_items(const InvalidationEvent& event, const InvalidationTarget* targets, uint32_t target_count,
                           bool radius_cull, ages_vsm_invalidation_item* out);

// True once a dynamic caster has been left alone for more than `threshold` frames.
bool becomes_static(const Caster& c, uint32_t frame, uint32_t threshold);
// An invalidated caster caches as dynamic from this frame on.
void mark_invalidated(Caster* c, uint32_t frame);
// After a POST phase: a dynamic caster without a stamp takes this frame, and one
// that `turns_static` returns to the static pages.
void age_dynamic_caster(Caster* c, uint32_t frame, bool turns_static);
// Maps that must move a newly static caster into their static pages.
uint32_t static_map_count(const EntryList& entries);
uint32_t write_static_items(const EntryList& entries, uint32_t first_instance, uint32_t instance_count,
                            ages_vsm_invalidation_item* out, uint32_t at);

}  // namespace vsm
}  // namespace ages

#endif
