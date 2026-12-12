// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VT/TexturePagePool.h and TexturePagePool.cpp (page pool, LRU);
//           Engine/Source/Runtime/Renderer/Private/VT/TexturePageMap.h and TexturePageMap.cpp (page map, table updates);
//           Engine/Source/Runtime/Renderer/Private/VT/VirtualTextureSystem.cpp (GatherRequestsTask, SubmitRequests,
//             FlushCache), UniquePageList.h, UniqueRequestList.h, VirtualTextureShared.h (requests, priorities);
//           Engine/Source/Runtime/Renderer/Private/VT/VirtualTexturePhysicalSpace.cpp (UpdateResidencyTracking);
//           Engine/Source/Runtime/Engine/Private/VT/RuntimeVirtualTexture.cpp (producer description, formats);
//           Engine/Source/Runtime/Renderer/Private/VT/RuntimeVirtualTextureRender.cpp (page UV range and view);
//           Engine/Source/Runtime/Engine/Private/VT/VirtualTextureScalability.cpp (defaults)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* Internal interface between the vt plugin (our code in native/systems/vt/src/)
 * and the ported CPU algorithms (native/systems/vt/epic/). Not part of the public
 * ABI and not parsed by gen_bindings.py; C11 and C++17.
 *
 * Changes from UE, applied everywhere below:
 *   - one page table per virtual texture, one layer group per page, so one pool
 *     slot is mapped by at most one (texture, address, level);
 *   - no adaptive tables, no producer mip bias, no 16-bit table entries;
 *   - memory comes from ages_host_api (tag AGES_MEM_GENERAL);
 *   - everything is single threaded.
 * Invariant: every occupied pool slot is mapped in its texture's page map at its
 * own level. State load rebuilds the maps from the pools (DESIGN section 7). */
#ifndef AGES_EPIC_VT_EPIC_H
#define AGES_EPIC_VT_EPIC_H

#include "ages/ages_vt.h"
#include "ages/epic/ages_pagepool.h"

AGES_BEGIN_C

#define AGES_VT_EPIC_NONE 0xFFFFFFFFu
/* r.VT.RVT.DirtyPagesKeptMappedFrames: an invalidated page used this recently
 * stays visible until it is rendered again. */
#define AGES_VT_EPIC_KEEP_DIRTY_FRAMES 8u

/* ---- Morton ------------------------------------------------------------- */
static inline uint32_t ages_vt_epic_part_bits(uint32_t x)
{
    x &= 0x0000ffffu;
    x = (x | (x << 8)) & 0x00ff00ffu;
    x = (x | (x << 4)) & 0x0f0f0f0fu;
    x = (x | (x << 2)) & 0x33333333u;
    x = (x | (x << 1)) & 0x55555555u;
    return x;
}
static inline uint32_t ages_vt_epic_compact_bits(uint32_t x)
{
    x &= 0x55555555u;
    x = (x | (x >> 1)) & 0x33333333u;
    x = (x | (x >> 2)) & 0x0f0f0f0fu;
    x = (x | (x >> 4)) & 0x00ff00ffu;
    x = (x | (x >> 8)) & 0x0000ffffu;
    return x;
}
static inline uint32_t ages_vt_epic_morton(uint32_t x, uint32_t y)
{
    return ages_vt_epic_part_bits(x) | (ages_vt_epic_part_bits(y) << 1);
}

/* ---- page pool (FTexturePagePool) ----------------------------------------
 * The pool is the shared one in native/epic/pagepool (ages_pagepool); vt is its
 * AGES_PAGEPOOL_DOMAIN_VT user. These wrappers keep vt's names and limits. */

typedef struct ages_pagepool ages_vt_epic_pool;
typedef ages_pagepool_slot ages_vt_epic_slot;

#define AGES_VT_EPIC_SLOT_USED       AGES_PAGEPOOL_SLOT_USED
#define AGES_VT_EPIC_SLOT_LOCKED     AGES_PAGEPOOL_SLOT_LOCKED
#define AGES_VT_EPIC_SLOT_DIRTY      AGES_PAGEPOOL_SLOT_DIRTY       /* mapped, must be rendered again */
#define AGES_VT_EPIC_SLOT_DIRTY_HIGH AGES_PAGEPOOL_SLOT_DIRTY_HIGH  /* ... before other pages */

#define AGES_VT_EPIC_DOMAIN AGES_PAGEPOOL_DOMAIN_VT

/* num_slots includes the reserved slot 0. */
static inline ages_result ages_vt_epic_pool_create(const ages_host_api* host, uint32_t num_slots, ages_vt_epic_pool** out)
{
    *out = 0;
    if (num_slots > AGES_VT_MAX_POOL_WIDTH * AGES_VT_MAX_POOL_WIDTH)
        return AGES_ERR_INVALID_ARG;
    return ages_pagepool_create(host, num_slots, out);
}
static inline void ages_vt_epic_pool_destroy(ages_vt_epic_pool* pool) { ages_pagepool_destroy(pool); }
/* A slot can be taken without touching one used within `threshold` frames. */
static inline int ages_vt_epic_pool_any_free(const ages_vt_epic_pool* pool, uint32_t frame, uint32_t threshold)
{
    return ages_pagepool_any_free(pool, AGES_VT_EPIC_DOMAIN, frame, threshold);
}
/* Takes the least recently used slot (finer levels first among equal frames).
 * *evicted receives its old contents (flags 0 if it was empty) so the caller can
 * unmap them. Returns AGES_VT_EPIC_NONE when every slot is locked. */
static inline uint32_t ages_vt_epic_pool_alloc(ages_vt_epic_pool* pool, uint32_t frame, uint32_t owner, uint32_t vaddress,
                                               uint32_t level, int locked, ages_vt_epic_slot* evicted)
{
    return ages_pagepool_alloc(pool, AGES_VT_EPIC_DOMAIN, frame, owner, vaddress, level, locked, evicted);
}
static inline void ages_vt_epic_pool_free(ages_vt_epic_pool* pool, uint32_t slot) { ages_pagepool_free(pool, slot); }
static inline void ages_vt_epic_pool_lock(ages_vt_epic_pool* pool, uint32_t slot) { ages_pagepool_lock(pool, slot); }
static inline void ages_vt_epic_pool_unlock(ages_vt_epic_pool* pool, uint32_t frame, uint32_t slot)
{
    ages_pagepool_unlock(pool, frame, slot);
}
static inline void ages_vt_epic_pool_touch(ages_vt_epic_pool* pool, uint32_t frame, uint32_t slot)
{
    ages_pagepool_touch(pool, frame, slot);
}
static inline uint32_t ages_vt_epic_pool_find(const ages_vt_epic_pool* pool, uint32_t owner, uint32_t vaddress, uint32_t level)
{
    return ages_pagepool_find(pool, AGES_VT_EPIC_DOMAIN, owner, vaddress, level);
}
/* The resident page at `level` or the nearest coarser one up to max_level. */
static inline uint32_t ages_vt_epic_pool_find_nearest(const ages_vt_epic_pool* pool, uint32_t owner, uint32_t vaddress,
                                                      uint32_t level, uint32_t max_level, uint32_t* out_level)
{
    return ages_pagepool_find_nearest(pool, AGES_VT_EPIC_DOMAIN, owner, vaddress, level, max_level, out_level);
}
static inline void ages_vt_epic_pool_get(const ages_vt_epic_pool* pool, uint32_t slot, ages_vt_epic_slot* out)
{
    ages_pagepool_get(pool, slot, out);
}
static inline void ages_vt_epic_pool_set_flags(ages_vt_epic_pool* pool, uint32_t slot, uint32_t set, uint32_t clear)
{
    ages_pagepool_set_flags(pool, slot, set, clear);
}
/* State load only: place a saved slot into an empty one. AGES_ERR_CORRUPT_DATA if
 * the slot is out of range or taken, or the (owner, address, level) is a duplicate. */
static inline ages_result ages_vt_epic_pool_restore(ages_vt_epic_pool* pool, uint32_t slot, const ages_vt_epic_slot* in)
{
    ages_vt_epic_slot checked = *in;
    if (in->level >= AGES_VT_MAX_LEVELS)
        return AGES_ERR_CORRUPT_DATA;
    checked.flags &= ~AGES_PAGEPOOL_DOMAIN_MASK;   /* a saved vt pool only holds vt pages */
    return ages_pagepool_restore(pool, slot, &checked);
}
static inline uint32_t ages_vt_epic_pool_num_slots(const ages_vt_epic_pool* pool) { return ages_pagepool_num_slots(pool); }
static inline uint32_t ages_vt_epic_pool_num_used(const ages_vt_epic_pool* pool) { return ages_pagepool_num_used(pool); }
static inline uint32_t ages_vt_epic_pool_num_locked(const ages_vt_epic_pool* pool) { return ages_pagepool_num_locked(pool); }
static inline uint32_t ages_vt_epic_pool_num_visible(const ages_vt_epic_pool* pool, uint32_t since_frame)
{
    return ages_pagepool_num_visible(pool, since_frame);
}

/* ---- page map and table updates (FTexturePageMap) ------------------------ */

typedef struct ages_vt_epic_map ages_vt_epic_map;

ages_result ages_vt_epic_map_create(const ages_host_api* host, uint32_t width_in_pages, uint32_t height_in_pages,
                                    uint32_t max_level, ages_vt_epic_map** out);
void ages_vt_epic_map_destroy(ages_vt_epic_map* map);
/* Both mark the page's region for rewriting. After an unmap the region shows the
 * nearest mapped ancestor (or 0), with finer mappings drawn on top. */
ages_result ages_vt_epic_map_set(ages_vt_epic_map* map, uint32_t vaddress, uint32_t level, uint32_t ptile);
void ages_vt_epic_map_clear(ages_vt_epic_map* map, uint32_t vaddress, uint32_t level);
uint32_t ages_vt_epic_map_find(const ages_vt_epic_map* map, uint32_t vaddress, uint32_t level); /* ptile or NONE */
void ages_vt_epic_map_mark_all(ages_vt_epic_map* map);                  /* full refresh */
/* Writes pending quads, grouped by mip (counts per mip in mip_count), painter's
 * order inside a mip (ExpandPageTableUpdatePainters). A pending region that does
 * not fit stays pending; returns the number of records written and sets *more. */
uint32_t ages_vt_epic_map_drain(ages_vt_epic_map* map, ages_vt_table_write* out, uint32_t capacity,
                                uint32_t mip_count[AGES_VT_MAX_LEVELS], int* more);

/* ---- requests and update (FVirtualTextureSystem) -------------------------- */

typedef struct ages_vt_epic_texture {
    ages_vt_epic_map* map;            /* null: table id not in use */
    ages_vt_epic_pool* pool;
    uint32_t width_in_pages, height_in_pages;
    uint32_t max_level;
    uint32_t priority;
    uint32_t flags;                   /* AGES_VT_TEXTURE_* */
    uint32_t pool_width;              /* slot -> (x, y) */
    uint32_t root_mapped;             /* in/out: coarsest level resident; nothing finer before that */
    uint32_t continuous_cursor;       /* in/out */
    uint64_t created_frame;           /* older feedback is ignored for this id */
    float mip_bias;
} ages_vt_epic_texture;

/* Unique requested pages with counts (FUniquePageList). */
typedef struct ages_vt_epic_requests ages_vt_epic_requests;
ages_result ages_vt_epic_requests_create(const ages_host_api* host, ages_vt_epic_requests** out);
void ages_vt_epic_requests_destroy(ages_vt_epic_requests* requests);
void ages_vt_epic_requests_clear(ages_vt_epic_requests* requests);
/* Validates each word against textures[16]; returns the number of invalid words. */
uint32_t ages_vt_epic_requests_add_words(ages_vt_epic_requests* requests, const ages_vt_epic_texture* textures,
                                         const uint32_t* words, uint32_t count, uint64_t frame_rendered);
ages_result ages_vt_epic_requests_add(ages_vt_epic_requests* requests, uint32_t table_id, uint32_t x, uint32_t y,
                                      uint32_t level, uint32_t count);

typedef struct ages_vt_epic_produced {
    uint32_t table_id;
    uint32_t slot;
    uint32_t vaddress;
    uint32_t level;
    uint32_t priority;
    uint32_t flags;                   /* AGES_VT_PAGE_* (CLEAR comes from the texture) */
} ages_vt_epic_produced;

typedef struct ages_vt_epic_stats {
    uint32_t requested, resident, produced, throttled, failed;
} ages_vt_epic_stats;

/* One frame: locked (root) pages first, then dirty pages, then requests by
 * priority (with prefetch), then continuous updates, all inside the budgets of
 * `quality` and `frame_flags` (AGES_VT_FRAME_*) and at most `capacity` pages.
 * Maps every produced page and unmaps every evicted one. Clears `requests`
 * except entries left over by a budget, which are dropped too (feedback asks
 * again next frame). */
uint32_t ages_vt_epic_update(ages_vt_epic_requests* requests, ages_vt_epic_texture textures[AGES_VT_MAX_TEXTURES],
                             const ages_vt_quality* quality, uint32_t frame, uint32_t frame_flags,
                             ages_vt_epic_produced* out, uint32_t capacity, ages_vt_epic_stats* stats);
/* Give back a produced page the engine could not render. */
void ages_vt_epic_discard(ages_vt_epic_texture* texture, uint32_t slot);
/* Dirty or drop the pages of every level whose rectangle, border included,
 * touches `texels` = {min x, min y, max x, max y} of level 0
 * (FTexturePagePool::EvictPages with a region). Pages unused for more than
 * keep_frames are dropped; locked and recent ones stay mapped and are marked
 * dirty. priority is AGES_VT_INVALIDATE_*. */
void ages_vt_epic_invalidate(ages_vt_epic_texture* texture, uint32_t table_id, uint32_t frame, uint32_t keep_frames,
                             uint32_t tile_size, uint32_t tile_border, const uint32_t texels[4], uint32_t priority);
/* Remove all pages of a texture (destroy, flush); locked ones too. */
void ages_vt_epic_evict_texture(ages_vt_epic_texture* texture, uint32_t table_id);

/* ---- residency (FVirtualTexturePhysicalSpace) ----------------------------- */
void ages_vt_epic_residency(float* mip_bias, uint32_t* last_oversubscribed, uint32_t frame, uint32_t num_pages,
                            uint32_t num_locked, uint32_t num_visible, const ages_vt_quality* quality);

/* ---- runtime virtual texture (URuntimeVirtualTexture) --------------------- */
void ages_vt_epic_default_quality(ages_vt_quality* out);
void ages_vt_epic_clamp_quality(ages_vt_quality* inout);
/* Layer count, formats and sRGB flags of a material type; AGES_ERR_UNSUPPORTED
 * for the reserved ones. */
ages_result ages_vt_epic_layers(uint32_t material_type, uint32_t compress, ages_vt_pool_desc* inout);
ages_result ages_vt_epic_describe_rvt(const ages_vt_rvt_settings* settings, const ages_vt_volume* volume,
                                      ages_vt_pool_desc* out_pool, ages_vt_texture_desc* out_texture);
uint32_t ages_vt_epic_max_level(uint32_t width_in_pages, uint32_t height_in_pages, uint32_t remove_low_mips);
/* Fills every field of *page that follows from the volume and the page. */
void ages_vt_epic_page_view(const ages_vt_texture_desc* texture, const ages_vt_pool_desc* pool,
                            uint32_t vaddress, uint32_t level, ages_vt_page* page);
/* Level-0 texels under a host-space box, as {min x, min y, max x, max y};
 * 0 if the box misses the volume's footprint (height is not tested). */
int ages_vt_epic_box_to_texels(const ages_vt_texture_desc* texture, uint32_t tile_size, const double aabb_min[3],
                               const double aabb_max[3], uint32_t out[4]);
void ages_vt_epic_constants(const ages_vt_texture_desc* texture, const ages_vt_pool_desc* pool,
                            uint32_t table_id, uint32_t max_level, float mip_bias, uint32_t max_anisotropy,
                            int root_mapped, const double render_origin[3], ages_vt_gpu_texture* out);

AGES_END_C

#endif /* AGES_EPIC_VT_EPIC_H */
