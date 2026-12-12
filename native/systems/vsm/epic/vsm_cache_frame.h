// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapCacheManager.cpp
// Original: Engine/Source/Runtime/Renderer/Private/Shadows/ShadowSceneRenderer.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// What happens to the cache entries over one frame: reference, distant refresh,
// id handout and retention, next data, and the mark after rendering.
#ifndef AGES_VSM_CACHE_FRAME_H
#define AGES_VSM_CACHE_FRAME_H

#include "epic/vsm_array.h"

namespace ages {
namespace vsm {

// A (view, light) pair uses the entry this frame; the first one to do so owns
// its setup and rendering.
void reference_entry(CacheEntry* e, uint32_t pair, uint32_t frame, bool transient_view);

// One distant light, the longest waiting, refreshes this frame.
void schedule_distant(EntryList& entries, uint32_t frame);

// Ids for this frame: directional, then local, then the unreferenced entries
// that keep their pages a while longer. Entries that expire are marked dead.
void allocate_ids(EntryList& entries, const ages_vsm_config& config, uint32_t frame, bool cache_enabled,
                  IdAllocator* ids);

// Whether the entry's pages are rendered this frame.
inline bool entry_renders(const CacheEntry* e)
{
    return e->referenced && !e->dead && e->vsm_id >= 0 && !e->fully_cached();
}

// Projection records to upload, and the span of last frame's ids that next data
// has to cover.
void count_records(const EntryList& entries, uint32_t* record_count, uint32_t* next_data_count);
// Fills the records with their ids, and where each of last frame's maps went.
// `next_data` arrives zeroed.
void write_records(const EntryList& entries, uint32_t* ids, ProjectionRecord* records,
                   ages_vsm_next_data* next_data);

// The entry's pages were rendered in `frame`.
void mark_rendered(CacheEntry* e, uint32_t frame);

}  // namespace vsm
}  // namespace ages

#endif
