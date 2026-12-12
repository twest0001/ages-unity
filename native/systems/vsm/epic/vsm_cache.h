// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapCacheManager.cpp
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapCacheManager.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Cache entries: one per (light, view) for clipmaps and one per light for local
// lights, each with the per-map data that decides whether cached pages stay.
#ifndef AGES_VSM_CACHE_H
#define AGES_VSM_CACHE_H

#include "ages/core/array.hpp"
#include "epic/vsm_gpu_layout.h"
#include "src/vsm_math.h"

namespace ages {
namespace vsm {

constexpr uint32_t kMaxMapsPerEntry = 32; // clipmap levels

// What the per-page HZB needs to test against last frame's projection.
struct HzbMetadata {
    M4 tw_to_clip;
    D3 pre_view_translation;
    uint32_t valid;
    uint32_t _pad;
};

struct CacheMap {
    // Clipmap level: the placement its cached pages were rendered with.
    double view_center_z;
    double view_radius_z;
    int64_t page_space_x;
    int64_t page_space_y;
    double wpo_threshold_sq;
    // This frame, for ages_vsm_next_data.
    uint32_t next_flags;
    int32_t page_offset_x;
    int32_t page_offset_y;
    ProjectionRecord record;
    // This frame's render parameters (set up before rendering, not saved).
    M4 tw_to_clip;
    D3 pre_view_translation;
    double lod_scale;
    double range_cull_distance;
    double depth_cull_min;
    double depth_cull_max;
    HzbMetadata hzb_current;
    HzbMetadata hzb_prev;
};

struct CacheEntry {
    uint64_t light;
    uint64_t view; // 0 for local lights
    int32_t type;  // AGES_VSM_LIGHT_*
    uint32_t map_count;

    // Cache keys. Clipmap: light direction and first level. Local: light
    // direction (spot), position and the distant flag.
    float key_direction[3];
    int32_t key_first_level;
    double key_position[3];
    uint32_t key_distant;

    double origin[3];
    double radius; // <= 0: unbounded
    int32_t rendered_frame;  // -1: cached contents are invalid
    int32_t scheduled_frame; // distant lights
    uint32_t uncached;
    uint32_t receiver_mask;
    uint32_t last_referenced_frame;
    int32_t vsm_id;
    int32_t prev_vsm_id;

    // Frame state.
    uint32_t referenced;
    uint32_t dead;      // owner destroyed while a frame was open
    uint32_t transient; // drop at the end of the frame
    uint32_t rendering; // has raster views this frame
    uint32_t primary_pair;

    CacheMap* maps() { return reinterpret_cast<CacheMap*>(this + 1); }
    const CacheMap* maps() const { return reinterpret_cast<const CacheMap*>(this + 1); }

    void invalidate() { rendered_frame = -1; }
    bool invalidated() const { return rendered_frame < 0; }
    bool fully_cached() const { return key_distant != 0 && rendered_frame >= 0; }
    bool affects(D3 center, double sphere_radius) const
    {
        if (radius <= 0.0) return true;
        const D3 d = sub(center, d3(origin));
        const double r = radius + sphere_radius;
        return dot(d, d) <= r * r;
    }
};
static_assert(sizeof(CacheEntry) % 8 == 0, "maps follow the entry");

// Entries sorted by (light, view), so iteration order never depends on history.
class EntryList {
public:
    EntryList() = default;
    ~EntryList() { clear(); }
    EntryList(const EntryList&) = delete;
    EntryList& operator=(const EntryList&) = delete;
    void init(Host host);
    void clear();

    uint32_t size() const { return entries_.size(); }
    CacheEntry* operator[](uint32_t i) const { return entries_[i]; }
    CacheEntry* find(uint64_t light, uint64_t view) const;
    // Reuses the entry when the map count matches, else replaces it. Null = out of memory.
    CacheEntry* find_or_create(uint64_t light, uint64_t view, int32_t type, uint32_t map_count);
    void remove_at(uint32_t i);

private:
    uint32_t lower_bound(uint64_t light, uint64_t view) const;
    Host host_;
    Array<CacheEntry*> entries_;
};

// The per-light state change test, before the maps are updated.
void update_entry_state(CacheEntry* e, bool key_changed, bool force_invalidate, bool receiver_mask);
// Clipmap level: keep the cached placement while it is still usable.
void update_clipmap_level(CacheMap* m, int32_t rendered_frame, int64_t page_x, int64_t page_y, double level_radius,
                          double view_center_z, double view_radius_z, double wpo_threshold_sq);
// Local light maps and unreferenced maps: no panning.
void update_map(CacheMap* m, int32_t rendered_frame);
// Record the projection a map is about to be rendered with.
void update_hzb_metadata(CacheMap* m);

struct DynamicResolution {
    float bias;
    uint32_t last_over_frame;
};
void update_dynamic_resolution(DynamicResolution* s, const ages_vsm_config& config, uint32_t pool_pages,
                               uint32_t scene_frame, const ages_vsm_gpu_feedback& feedback);

}  // namespace vsm
}  // namespace ages

#endif
