// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapCacheManager.cpp
// Original: Engine/Source/Runtime/Renderer/Private/Shadows/ShadowSceneRenderer.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "epic/vsm_cache_frame.h"

namespace ages {
namespace vsm {

namespace {

void assign_id(CacheEntry* e, IdAllocator* ids, uint32_t max_full)
{
    e->prev_vsm_id = e->vsm_id;
    e->vsm_id = ids->alloc(e->type != AGES_VSM_LIGHT_DIRECTIONAL && e->key_distant, e->map_count, max_full);
    if (e->vsm_id < 0) e->invalidate();
}

}  // namespace

void reference_entry(CacheEntry* e, uint32_t pair, uint32_t frame, bool transient_view)
{
    if (!e->referenced) {
        e->referenced = 1;
        e->primary_pair = pair;
        e->transient = transient_view ? 1u : 0u;
        e->last_referenced_frame = frame;
    } else if (!transient_view) {
        e->transient = 0;  // a lasting view also uses this local light
    }
}

void schedule_distant(EntryList& entries, uint32_t frame)
{
    CacheEntry* oldest = nullptr;
    int64_t oldest_age = -1;
    for (uint32_t i = 0; i < entries.size(); ++i) {
        CacheEntry* e = entries[i];
        if (!e->referenced || !e->fully_cached()) continue;
        const int64_t age = e->scheduled_frame < 0 ? int64_t(1) << 40
                                                   : static_cast<int64_t>(frame) - e->scheduled_frame;
        if (age > oldest_age) {
            oldest = e;
            oldest_age = age;
        }
    }
    if (oldest) oldest->scheduled_frame = static_cast<int32_t>(frame);
}

void allocate_ids(EntryList& entries, const ages_vsm_config& config, uint32_t frame, bool cache_enabled,
                  IdAllocator* ids)
{
    const uint32_t max_full = pool_layout(config).max_full_maps;
    for (int local = 0; local < 2; ++local) {
        for (uint32_t i = 0; i < entries.size(); ++i) {
            CacheEntry* e = entries[i];
            if (e->referenced && !e->dead && (e->type != AGES_VSM_LIGHT_DIRECTIONAL) == (local != 0))
                assign_id(e, ids, max_full);
        }
    }
    for (uint32_t i = 0; i < entries.size(); ++i) {
        CacheEntry* e = entries[i];
        if (e->referenced || e->dead) continue;
        const uint32_t age = frame - e->last_referenced_frame;
        if (!cache_enabled || e->vsm_id < 0 || e->transient || age > config.max_light_age_frames) {
            e->dead = 1;
            continue;
        }
        assign_id(e, ids, max_full);
        if (e->vsm_id < 0) {
            e->dead = 1;
            continue;
        }
        for (uint32_t m = 0; m < e->map_count; ++m) {
            update_map(&e->maps()[m], e->rendered_frame);
            e->maps()[m].record.flags |= kProjFlagUnreferenced;
        }
    }
}

void count_records(const EntryList& entries, uint32_t* record_count, uint32_t* next_data_count)
{
    uint32_t records = 0, next = 0;
    for (uint32_t i = 0; i < entries.size(); ++i) {
        const CacheEntry* e = entries[i];
        if (e->dead || e->vsm_id < 0) continue;
        records += e->map_count;
        if (e->prev_vsm_id >= 0) {
            const uint32_t end = static_cast<uint32_t>(e->prev_vsm_id) + e->map_count;
            if (end > next) next = end;
        }
    }
    *record_count = records;
    *next_data_count = next;
}

void write_records(const EntryList& entries, uint32_t* ids, ProjectionRecord* records,
                   ages_vsm_next_data* next_data)
{
    uint32_t r = 0;
    for (uint32_t i = 0; i < entries.size(); ++i) {
        const CacheEntry* e = entries[i];
        if (e->dead || e->vsm_id < 0) continue;
        for (uint32_t m = 0; m < e->map_count; ++m, ++r) {
            const CacheMap& map = e->maps()[m];
            ids[r] = static_cast<uint32_t>(e->vsm_id) + m;
            records[r] = map.record;
            if (e->prev_vsm_id < 0) continue;
            ages_vsm_next_data& n = next_data[static_cast<uint32_t>(e->prev_vsm_id) + m];
            n.flags = map.next_flags | AGES_VSM_NEXT_ID_VALID;
            n.next_id = e->vsm_id + static_cast<int32_t>(m);
            n.page_offset_x = map.page_offset_x;
            n.page_offset_y = map.page_offset_y;
        }
    }
}

void mark_rendered(CacheEntry* e, uint32_t frame)
{
    e->rendered_frame = static_cast<int32_t>(frame);
    for (uint32_t m = 0; m < e->map_count; ++m) update_hzb_metadata(&e->maps()[m]);
}

}  // namespace vsm
}  // namespace ages
