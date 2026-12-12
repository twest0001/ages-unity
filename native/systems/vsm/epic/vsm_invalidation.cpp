// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapCacheManager.cpp
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapCacheManager.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "epic/vsm_invalidation.h"

namespace ages {
namespace vsm {

Cause classify_caster(int32_t phase, const Caster& c)
{
    const bool removed = (c.pending & kPendRemoved) != 0;
    const bool casts = casts_shadow(c.desc);
    const bool moved = (c.pending & kPendMoved) != 0 && c.desc.invalidation_mode != AGES_VSM_INVALIDATE_STATIC;
    if (phase == AGES_VSM_PHASE_PRE) {
        // Only what last frame's pages can contain.
        if (!c.gpu_known || !c.gpu_casts) return kCauseNone;
        if (removed || !casts) return kCauseRemoved;
        if (c.desc.invalidation_mode == AGES_VSM_INVALIDATE_ALWAYS || moved) return kCauseUpdated;
        if ((c.desc.flags & AGES_VSM_CASTER_DEFORMABLE) && c.desc.invalidation_mode == AGES_VSM_INVALIDATE_AUTO)
            return kCauseDeform;
        if (c.pending & kPendRevealed) return kCauseRevealed;
        return kCauseNone;
    }
    if (removed || !casts) return kCauseNone;
    if (!c.gpu_known || !c.gpu_casts) return kCauseAdded;
    return moved ? kCauseUpdated : kCauseNone;
}

bool marks_dynamic(Cause cause, const Caster& c)
{
    if (c.desc.invalidation_mode == AGES_VSM_INVALIDATE_STATIC) return false;
    if (cause == kCauseUpdated || cause == kCauseDeform) return true;
    return cause == kCauseAdded && (c.desc.flags & AGES_VSM_CASTER_OFTEN_MOVING) != 0;
}

bool collect_targets(const EntryList& entries, Array<InvalidationTarget>* out)
{
    out->clear();
    for (uint32_t i = 0; i < entries.size(); ++i) {
        const CacheEntry* e = entries[i];
        if (e->dead || e->vsm_id < 0 || e->fully_cached() || e->uncached || e->invalidated()) continue;
        InvalidationTarget t = {};
        memcpy(t.origin, e->origin, sizeof t.origin);
        t.radius = e->radius;
        t.vsm_id = e->vsm_id;
        t.map_count = e->map_count;
        t.receiver_mask = e->receiver_mask;
        if (!out->push(t)) return false;
    }
    return true;
}

uint32_t write_event_items(const InvalidationEvent& event, const InvalidationTarget* targets, uint32_t target_count,
                           bool radius_cull, ages_vsm_invalidation_item* out)
{
    if (event.cause == kCauseNone || event.instance_count == 0) return 0;
    uint32_t n = 0;
    for (uint32_t i = 0; i < target_count; ++i) {
        const InvalidationTarget& t = targets[i];
        // With a receiver mask, dynamic casters' pages are not cached.
        if (event.cached_as_dynamic && t.receiver_mask) continue;
        if (radius_cull && t.radius > 0.0) {
            const D3 d = sub(d3(event.center), d3(t.origin));
            const double r = t.radius + event.radius;
            if (dot(d, d) > r * r) continue;
        }
        for (uint32_t m = 0; m < t.map_count; ++m) {
            const uint32_t payload = static_cast<uint32_t>(t.vsm_id + static_cast<int32_t>(m)) << 8;
            n = add_batches(event.first_instance, event.instance_count, payload, out, n);
        }
    }
    return n;
}

bool becomes_static(const Caster& c, uint32_t frame, uint32_t threshold)
{
    if (!c.dynamic || c.last_invalidated == kNoFrame) return false;
    const uint32_t age = frame >= c.last_invalidated ? frame - c.last_invalidated : 0xFFFFFFFFu;
    return age > threshold;
}

uint32_t static_map_count(const EntryList& entries)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < entries.size(); ++i)
        if (!entries[i]->dead && entries[i]->vsm_id >= 0) n += entries[i]->map_count;
    return n;
}

uint32_t write_static_items(const EntryList& entries, uint32_t first_instance, uint32_t instance_count,
                            ages_vsm_invalidation_item* out, uint32_t at)
{
    for (uint32_t i = 0; i < entries.size(); ++i) {
        const CacheEntry* e = entries[i];
        if (e->dead || e->vsm_id < 0) continue;
        for (uint32_t m = 0; m < e->map_count; ++m) {
            const uint32_t payload =
                (static_cast<uint32_t>(e->vsm_id + static_cast<int32_t>(m)) << 8) | AGES_VSM_INVALIDATION_FORCE_STATIC;
            at = add_batches(first_instance, instance_count, payload, out, at);
        }
    }
    return at;
}

void mark_invalidated(Caster* c, uint32_t frame)
{
    c->dynamic = 1;
    c->last_invalidated = frame;
}

void age_dynamic_caster(Caster* c, uint32_t frame, bool turns_static)
{
    if (!c->dynamic) return;
    if (c->last_invalidated == kNoFrame) c->last_invalidated = frame;
    else if (turns_static) c->dynamic = 0;
}

}  // namespace vsm
}  // namespace ages
