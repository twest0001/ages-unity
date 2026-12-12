// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapCacheManager.cpp
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapCacheManager.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "epic/vsm_cache.h"

namespace ages {
namespace vsm {

void EntryList::init(Host host)
{
    host_ = host;
    entries_.init(host);
}

void EntryList::clear()
{
    for (uint32_t i = 0; i < entries_.size(); ++i) host_.free(entries_[i]);
    entries_.clear();
}

uint32_t EntryList::lower_bound(uint64_t light, uint64_t view) const
{
    uint32_t lo = 0, hi = entries_.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2u;
        const CacheEntry* e = entries_[mid];
        if (e->light < light || (e->light == light && e->view < view)) lo = mid + 1u;
        else hi = mid;
    }
    return lo;
}

CacheEntry* EntryList::find(uint64_t light, uint64_t view) const
{
    const uint32_t i = lower_bound(light, view);
    if (i < entries_.size() && entries_[i]->light == light && entries_[i]->view == view) return entries_[i];
    return nullptr;
}

CacheEntry* EntryList::find_or_create(uint64_t light, uint64_t view, int32_t type, uint32_t map_count)
{
    const uint32_t i = lower_bound(light, view);
    const bool present = i < entries_.size() && entries_[i]->light == light && entries_[i]->view == view;
    if (present && entries_[i]->map_count == map_count && entries_[i]->type == type) return entries_[i];

    const uint64_t bytes = sizeof(CacheEntry) + uint64_t(map_count) * sizeof(CacheMap);
    CacheEntry* e = static_cast<CacheEntry*>(host_.alloc_bytes(bytes, 16, AGES_MEM_STATE));
    if (!e) return nullptr;
    memset(static_cast<void*>(e), 0, bytes);
    e->light = light;
    e->view = view;
    e->type = type;
    e->map_count = map_count;
    e->rendered_frame = -1;
    e->scheduled_frame = -1;
    e->vsm_id = -1;
    e->prev_vsm_id = -1;
    for (uint32_t m = 0; m < map_count; ++m) e->maps()[m].record = default_projection_record();

    if (present) {
        host_.free(entries_[i]);
        entries_[i] = e;
    } else if (!entries_.insert(i, e)) {
        host_.free(e);
        return nullptr;
    }
    return e;
}

void EntryList::remove_at(uint32_t i)
{
    host_.free(entries_[i]);
    entries_.remove_at(i);
}

void update_entry_state(CacheEntry* e, bool key_changed, bool force_invalidate, bool receiver_mask)
{
    if (force_invalidate || key_changed) e->rendered_frame = -1;
    // Turning the receiver mask on or off leaves incomplete pages behind.
    if (receiver_mask != (e->receiver_mask != 0)) {
        e->rendered_frame = -1;
        e->receiver_mask = receiver_mask ? 1u : 0u;
    }
    // An invalidated light renders uncached for one frame, which is cheaper for a
    // light that moves every frame. The switch back to cached invalidates once
    // more because the static pages may not be initialised.
    const bool now_uncached = e->rendered_frame < 0;
    if (now_uncached != (e->uncached != 0)) {
        e->rendered_frame = -1;
        e->uncached = now_uncached ? 1u : 0u;
    }
}

void update_clipmap_level(CacheMap* m, int32_t rendered_frame, int64_t page_x, int64_t page_y, double level_radius,
                          double view_center_z, double view_radius_z, double wpo_threshold_sq)
{
    m->hzb_prev = m->hzb_current;

    bool valid = rendered_frame >= 0;
    valid = valid && view_radius_z == m->view_radius_z;
    if (valid) {
        // Too close to, or outside, the guard band of the cached depth range.
        const double delta_z = __builtin_fabs(view_center_z - m->view_center_z);
        if (delta_z + level_radius > 0.9 * m->view_radius_z) valid = false;
    }
    const int64_t dx = page_x - m->page_space_x;
    const int64_t dy = page_y - m->page_space_y;
    // A teleport: every page is new anyway, and the offset must fit an int.
    constexpr int64_t kMaxPan = 1 << 24;
    if (valid && (dx > kMaxPan || dx < -kMaxPan || dy > kMaxPan || dy < -kMaxPan)) valid = false;

    if (valid) {
        // The cached view centre and radius stay where they were.
        m->next_flags = AGES_VSM_NEXT_KEEP_PAGE;
        m->page_offset_x = static_cast<int32_t>(dx);
        m->page_offset_y = static_cast<int32_t>(dy);
    } else {
        m->next_flags = 0;
        m->page_offset_x = 0;
        m->page_offset_y = 0;
        m->view_center_z = view_center_z;
        m->view_radius_z = view_radius_z;
        m->wpo_threshold_sq = wpo_threshold_sq;
    }
    m->page_space_x = page_x;
    m->page_space_y = page_y;
}

void update_map(CacheMap* m, int32_t rendered_frame)
{
    m->hzb_prev = m->hzb_current;
    m->next_flags = rendered_frame >= 0 ? AGES_VSM_NEXT_KEEP_PAGE : 0u;
    m->page_offset_x = 0;
    m->page_offset_y = 0;
}

void update_hzb_metadata(CacheMap* m)
{
    m->hzb_current.tw_to_clip = m->tw_to_clip;
    m->hzb_current.pre_view_translation = m->pre_view_translation;
    m->hzb_current.valid = 1;
}

void update_dynamic_resolution(DynamicResolution* s, const ages_vsm_config& config, uint32_t pool_pages,
                               uint32_t scene_frame, const ages_vsm_gpu_feedback& feedback)
{
    const double max_load = config.dynamic_res_max_page_pool_load;
    if (!(config.flags & AGES_VSM_CFG_DYNAMIC_RESOLUTION) || !(max_load > 0.0) || pool_pages == 0) {
        s->bias = 0.0f;
        return;
    }
    constexpr double kDownLerp = 0.5;
    constexpr double kUpLerp = 0.1;
    constexpr uint32_t kFramesBeforeRaisingResolution = 10;

    const double allocation = 1.0 - static_cast<double>(feedback.free_physical_pages) / static_cast<double>(pool_pages);
    const double ratio = allocation / max_load;
    double target = 0.0;
    if (ratio > 0.0) target = max_d(0.0, feedback.global_resolution_lod_bias + __builtin_log2(ratio));
    if (!is_finite(target)) target = 0.0;

    double bias = s->bias;
    if (allocation > max_load) {
        s->last_over_frame = scene_frame;
        bias = lerp(bias, target, kDownLerp);
    } else if (scene_frame - s->last_over_frame > kFramesBeforeRaisingResolution) {
        bias = lerp(bias, target, kUpLerp);
    }
    s->bias = static_cast<float>(clamp(bias, 0.0, max_d(0.0, config.dynamic_res_max_lod_bias)));
}

}  // namespace vsm
}  // namespace ages
