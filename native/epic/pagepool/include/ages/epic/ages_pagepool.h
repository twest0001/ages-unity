// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VT/TexturePagePool.h and TexturePagePool.cpp (page pool, LRU)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* Shared physical page pool (docs/ARCHITECTURE.md section 7). One pool hands out
 * slots of a physical store (an atlas, a geometry page buffer, a shadow page
 * array) to several users, called domains: virtual textures, virtual geometry
 * streaming and virtual shadow maps. Replacement is least recently used, as in
 * UE's texture page pool. Plain C11, single threaded, no dependency on any
 * system. Not part of the public ABI and not parsed by gen_bindings.py.
 *
 * Changes from UE, applied everywhere below:
 *   - page mappings live with the caller (the caller unmaps what alloc evicts);
 *   - owners are small integer ids, and every slot also carries a domain;
 *   - a domain can have a reserved minimum and a maximum number of slots, so one
 *     user cannot push the others out of a shared store;
 *   - all storage is sized at creation and comes from ages_host_api.
 * Slot 0 is reserved: a table texel of 0 means "unmapped". */
#ifndef AGES_EPIC_PAGEPOOL_H
#define AGES_EPIC_PAGEPOOL_H

#include "ages/ages_abi.h"

AGES_BEGIN_C

#define AGES_PAGEPOOL_NONE 0xFFFFFFFFu
#define AGES_PAGEPOOL_MAX_SLOTS (1u << 20)
#define AGES_PAGEPOOL_MAX_LEVELS 16u

/* Domains. */
#define AGES_PAGEPOOL_DOMAIN_VT 0u    /* virtual texture pages */
#define AGES_PAGEPOOL_DOMAIN_VG 1u    /* virtual geometry streaming pages */
#define AGES_PAGEPOOL_DOMAIN_VSM 2u   /* virtual shadow map pages (when the host tracks them on the CPU) */
#define AGES_PAGEPOOL_DOMAIN_USER 3u  /* anything else */
#define AGES_PAGEPOOL_MAX_DOMAINS 4u

/* Slot flags. The domain sits in bits 8..9 of `flags`. */
#define AGES_PAGEPOOL_SLOT_USED       (1u << 0)
#define AGES_PAGEPOOL_SLOT_LOCKED     (1u << 1)
#define AGES_PAGEPOOL_SLOT_DIRTY      (1u << 2) /* mapped, must be produced again */
#define AGES_PAGEPOOL_SLOT_DIRTY_HIGH (1u << 3) /* ... before other pages */
#define AGES_PAGEPOOL_DOMAIN_SHIFT    8u
#define AGES_PAGEPOOL_DOMAIN_MASK     (3u << AGES_PAGEPOOL_DOMAIN_SHIFT)
#define AGES_PAGEPOOL_FLAGS_DOMAIN(f) (((f) & AGES_PAGEPOOL_DOMAIN_MASK) >> AGES_PAGEPOOL_DOMAIN_SHIFT)

typedef struct ages_pagepool ages_pagepool;

typedef struct ages_pagepool_slot {
    uint32_t owner;        /* texture table id, geometry asset id, light id ... (per domain) */
    uint32_t vaddress;     /* Morton or linear page address, low (2 * level) bits zero for Morton */
    uint32_t level;        /* < AGES_PAGEPOOL_MAX_LEVELS */
    uint32_t last_frame;
    uint32_t flags;        /* AGES_PAGEPOOL_SLOT_*, domain in bits 8..9 */
} ages_pagepool_slot;

/* num_slots includes the reserved slot 0. */
ages_result ages_pagepool_create(const ages_host_api* host, uint32_t num_slots, ages_pagepool** out);
void ages_pagepool_destroy(ages_pagepool* pool);

/* Limits for one domain: min_slots stay reserved (other domains never evict a
 * domain that holds no more than its minimum), max_slots caps it (0 = no cap;
 * at the cap the domain replaces its own oldest page). Minimums must fit in the
 * pool together. Returns AGES_ERR_INVALID_ARG otherwise. */
ages_result ages_pagepool_set_budget(ages_pagepool* pool, uint32_t domain, uint32_t min_slots, uint32_t max_slots);

/* A slot can be taken for `domain` without touching one used within `threshold` frames. */
int ages_pagepool_any_free(const ages_pagepool* pool, uint32_t domain, uint32_t frame, uint32_t threshold);
/* Takes the least recently used slot the domain may take (finer levels first
 * among equal frames). *evicted receives its old contents (flags 0 if it was
 * empty) so the caller can unmap them. Returns AGES_PAGEPOOL_NONE when no slot is
 * available (all locked, or reserved by other domains). */
uint32_t ages_pagepool_alloc(ages_pagepool* pool, uint32_t domain, uint32_t frame, uint32_t owner, uint32_t vaddress,
                             uint32_t level, int locked, ages_pagepool_slot* evicted);
void ages_pagepool_free(ages_pagepool* pool, uint32_t slot);
void ages_pagepool_lock(ages_pagepool* pool, uint32_t slot);
void ages_pagepool_unlock(ages_pagepool* pool, uint32_t frame, uint32_t slot);
void ages_pagepool_touch(ages_pagepool* pool, uint32_t frame, uint32_t slot);
uint32_t ages_pagepool_find(const ages_pagepool* pool, uint32_t domain, uint32_t owner, uint32_t vaddress, uint32_t level);
/* The resident page at `level` or the nearest coarser one up to max_level (Morton addresses). */
uint32_t ages_pagepool_find_nearest(const ages_pagepool* pool, uint32_t domain, uint32_t owner, uint32_t vaddress,
                                    uint32_t level, uint32_t max_level, uint32_t* out_level);
void ages_pagepool_get(const ages_pagepool* pool, uint32_t slot, ages_pagepool_slot* out);
void ages_pagepool_set_flags(ages_pagepool* pool, uint32_t slot, uint32_t set, uint32_t clear);
/* State load only: place a saved slot into an empty one. AGES_ERR_CORRUPT_DATA if
 * the slot is out of range or taken, the level is too large, or the
 * (domain, owner, address, level) is a duplicate. */
ages_result ages_pagepool_restore(ages_pagepool* pool, uint32_t slot, const ages_pagepool_slot* in);
uint32_t ages_pagepool_num_slots(const ages_pagepool* pool);                      /* without slot 0 */
uint32_t ages_pagepool_num_used(const ages_pagepool* pool);
uint32_t ages_pagepool_num_locked(const ages_pagepool* pool);
uint32_t ages_pagepool_num_visible(const ages_pagepool* pool, uint32_t since_frame);
uint32_t ages_pagepool_domain_used(const ages_pagepool* pool, uint32_t domain);
uint32_t ages_pagepool_domain_locked(const ages_pagepool* pool, uint32_t domain);

/* ---- frame planner --------------------------------------------------------
 * Residency for a CPU-driven user (virtual geometry streaming): the caller lists
 * the pages it wants this frame, most important first by `priority`; the
 * planner keeps resident ones alive and gives free or old slots to the best
 * missing ones, up to `max_loads` per frame, never taking a slot used within
 * `free_threshold` frames. The caller then streams each load into its slot and
 * unmaps each eviction. */
typedef struct ages_pagepool_request {
    uint32_t owner, vaddress, level;
    uint32_t priority;      /* larger first; ties keep list order */
} ages_pagepool_request;

typedef struct ages_pagepool_load {
    uint32_t request;       /* index into the request list */
    uint32_t slot;
    ages_pagepool_slot evicted;   /* flags 0: the slot was empty */
} ages_pagepool_load;

typedef struct ages_pagepool_plan {
    uint32_t resident;      /* requests already resident (touched this frame) */
    uint32_t loads;         /* entries written to out_loads */
    uint32_t deferred;      /* missing requests left for later (budget or no free slot) */
} ages_pagepool_plan;

ages_result ages_pagepool_plan_frame(ages_pagepool* pool, uint32_t domain, uint32_t frame, uint32_t free_threshold,
                                     uint32_t max_loads, const ages_pagepool_request* requests, uint32_t request_count,
                                     ages_pagepool_load* out_loads, uint32_t load_capacity, ages_pagepool_plan* out_plan);

AGES_END_C

#endif
