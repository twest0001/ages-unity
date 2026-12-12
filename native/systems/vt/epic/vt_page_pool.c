// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VT/TexturePagePool.cpp and TexturePagePool.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* Physical page pool: which page of which texture each atlas slot holds, with
 * least-recently-used replacement. Changed from UE: page mappings live in the
 * page map (the caller unmaps what alloc evicts), owners are texture ids, and
 * all storage is sized at creation. */

#include <string.h>

#include "ages/epic/ages_vt_epic.h"

typedef struct vt_slot {
    ages_vt_epic_slot s;
    uint32_t hash_next;   /* AGES_VT_EPIC_NONE ends a chain */
    uint32_t heap_index;  /* AGES_VT_EPIC_NONE: not in the heap (locked, or slot 0) */
} vt_slot;

struct ages_vt_epic_pool {
    const ages_host_api* host;
    uint32_t num;         /* slots including the reserved slot 0 */
    uint32_t num_used;
    uint32_t num_locked;
    uint32_t heap_count;
    uint32_t hash_mask;
    vt_slot* slots;
    uint32_t* heap;       /* min-heap of slot indices: top = next to be replaced */
    uint32_t* hash;
};

/* Oldest first; among equal frames the finer level first, so that a parent is
 * not replaced before its children. */
static uint64_t vt_key(const ages_vt_epic_pool* p, uint32_t slot)
{
    const ages_vt_epic_slot* s = &p->slots[slot].s;
    if (!(s->flags & AGES_VT_EPIC_SLOT_USED))
        return 0;
    return ((uint64_t)s->last_frame << 4) + (s->level & 0xfu);
}

static int vt_less(const ages_vt_epic_pool* p, uint32_t a, uint32_t b)
{
    uint64_t ka = vt_key(p, a), kb = vt_key(p, b);
    return ka != kb ? ka < kb : a < b;
}

static void vt_heap_put(ages_vt_epic_pool* p, uint32_t at, uint32_t slot)
{
    p->heap[at] = slot;
    p->slots[slot].heap_index = at;
}

static void vt_heap_up(ages_vt_epic_pool* p, uint32_t at)
{
    uint32_t slot = p->heap[at];
    while (at > 0) {
        uint32_t parent = (at - 1u) / 2u;
        if (!vt_less(p, slot, p->heap[parent]))
            break;
        vt_heap_put(p, at, p->heap[parent]);
        at = parent;
    }
    vt_heap_put(p, at, slot);
}

static void vt_heap_down(ages_vt_epic_pool* p, uint32_t at)
{
    uint32_t slot = p->heap[at];
    for (;;) {
        uint32_t child = at * 2u + 1u;
        if (child >= p->heap_count)
            break;
        if (child + 1u < p->heap_count && vt_less(p, p->heap[child + 1u], p->heap[child]))
            ++child;
        if (!vt_less(p, p->heap[child], slot))
            break;
        vt_heap_put(p, at, p->heap[child]);
        at = child;
    }
    vt_heap_put(p, at, slot);
}

static void vt_heap_fix(ages_vt_epic_pool* p, uint32_t slot)
{
    uint32_t at = p->slots[slot].heap_index;
    if (at == AGES_VT_EPIC_NONE)
        return;
    vt_heap_up(p, at);
    vt_heap_down(p, p->slots[slot].heap_index);
}

static void vt_heap_insert(ages_vt_epic_pool* p, uint32_t slot)
{
    vt_heap_put(p, p->heap_count, slot);
    p->heap_count++;
    vt_heap_up(p, p->heap_count - 1u);
}

static void vt_heap_remove(ages_vt_epic_pool* p, uint32_t slot)
{
    uint32_t at = p->slots[slot].heap_index;
    if (at == AGES_VT_EPIC_NONE)
        return;
    p->slots[slot].heap_index = AGES_VT_EPIC_NONE;
    p->heap_count--;
    if (at != p->heap_count) {
        uint32_t moved = p->heap[p->heap_count];
        vt_heap_put(p, at, moved);
        vt_heap_fix(p, moved);
    }
}

static uint32_t vt_hash_of(const ages_vt_epic_pool* p, uint32_t owner, uint32_t vaddress, uint32_t level)
{
    uint32_t h = vaddress * 2654435761u;
    h ^= (owner * 31u + level) * 2246822519u;
    h ^= h >> 15;
    return h & p->hash_mask;
}

static void vt_hash_add(ages_vt_epic_pool* p, uint32_t slot)
{
    const ages_vt_epic_slot* s = &p->slots[slot].s;
    uint32_t b = vt_hash_of(p, s->owner, s->vaddress, s->level);
    p->slots[slot].hash_next = p->hash[b];
    p->hash[b] = slot;
}

static void vt_hash_remove(ages_vt_epic_pool* p, uint32_t slot)
{
    const ages_vt_epic_slot* s = &p->slots[slot].s;
    uint32_t* link = &p->hash[vt_hash_of(p, s->owner, s->vaddress, s->level)];
    while (*link != AGES_VT_EPIC_NONE) {
        if (*link == slot) {
            *link = p->slots[slot].hash_next;
            break;
        }
        link = &p->slots[*link].hash_next;
    }
    p->slots[slot].hash_next = AGES_VT_EPIC_NONE;
}

ages_result ages_vt_epic_pool_create(const ages_host_api* host, uint32_t num_slots, ages_vt_epic_pool** out)
{
    ages_vt_epic_pool* p;
    uint32_t i, buckets = 1;
    *out = 0;
    if (num_slots < 2 || num_slots > AGES_VT_MAX_POOL_WIDTH * AGES_VT_MAX_POOL_WIDTH)
        return AGES_ERR_INVALID_ARG;
    while (buckets < num_slots)
        buckets *= 2u;
    p = (ages_vt_epic_pool*)host->mem_alloc(host->user, sizeof(*p), 8, AGES_MEM_GENERAL);
    if (!p)
        return AGES_ERR_OUT_OF_MEMORY;
    memset(p, 0, sizeof(*p));
    p->host = host;
    p->num = num_slots;
    p->hash_mask = buckets - 1u;
    p->slots = (vt_slot*)host->mem_alloc(host->user, (uint64_t)num_slots * sizeof(vt_slot), 8, AGES_MEM_GENERAL);
    p->heap = (uint32_t*)host->mem_alloc(host->user, (uint64_t)num_slots * 4u, 8, AGES_MEM_GENERAL);
    p->hash = (uint32_t*)host->mem_alloc(host->user, (uint64_t)buckets * 4u, 8, AGES_MEM_GENERAL);
    if (!p->slots || !p->heap || !p->hash) {
        ages_vt_epic_pool_destroy(p);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    memset(p->slots, 0, (size_t)num_slots * sizeof(vt_slot));
    memset(p->hash, 0xff, (size_t)buckets * 4u);
    for (i = 0; i < num_slots; ++i) {
        p->slots[i].hash_next = AGES_VT_EPIC_NONE;
        p->slots[i].heap_index = AGES_VT_EPIC_NONE;
    }
    for (i = 1; i < num_slots; ++i)   /* slot 0 stays out: texel 0 means unmapped */
        vt_heap_insert(p, i);
    *out = p;
    return AGES_OK;
}

void ages_vt_epic_pool_destroy(ages_vt_epic_pool* p)
{
    const ages_host_api* host;
    if (!p)
        return;
    host = p->host;
    if (p->slots)
        host->mem_free(host->user, p->slots);
    if (p->heap)
        host->mem_free(host->user, p->heap);
    if (p->hash)
        host->mem_free(host->user, p->hash);
    host->mem_free(host->user, p);
}

int ages_vt_epic_pool_any_free(const ages_vt_epic_pool* p, uint32_t frame, uint32_t threshold)
{
    const ages_vt_epic_slot* s;
    if (p->heap_count == 0)
        return 0;
    s = &p->slots[p->heap[0]].s;
    if (!(s->flags & AGES_VT_EPIC_SLOT_USED))
        return 1;
    return (uint64_t)s->last_frame + threshold < frame;
}

uint32_t ages_vt_epic_pool_alloc(ages_vt_epic_pool* p, uint32_t frame, uint32_t owner, uint32_t vaddress,
                                 uint32_t level, int locked, ages_vt_epic_slot* evicted)
{
    uint32_t slot;
    ages_vt_epic_slot* s;
    memset(evicted, 0, sizeof(*evicted));
    if (p->heap_count == 0)
        return AGES_VT_EPIC_NONE;
    slot = p->heap[0];
    s = &p->slots[slot].s;
    if (s->flags & AGES_VT_EPIC_SLOT_USED) {
        *evicted = *s;
        vt_hash_remove(p, slot);
        p->num_used--;
    }
    s->owner = owner;
    s->vaddress = vaddress;
    s->level = level;
    s->last_frame = frame;
    s->flags = AGES_VT_EPIC_SLOT_USED;
    vt_hash_add(p, slot);
    p->num_used++;
    if (locked)
        ages_vt_epic_pool_lock(p, slot);
    else
        vt_heap_fix(p, slot);
    return slot;
}

void ages_vt_epic_pool_free(ages_vt_epic_pool* p, uint32_t slot)
{
    ages_vt_epic_slot* s;
    if (slot == 0 || slot >= p->num)
        return;
    s = &p->slots[slot].s;
    if (!(s->flags & AGES_VT_EPIC_SLOT_USED))
        return;
    vt_hash_remove(p, slot);
    p->num_used--;
    if (s->flags & AGES_VT_EPIC_SLOT_LOCKED)
        p->num_locked--;
    memset(s, 0, sizeof(*s));
    if (p->slots[slot].heap_index == AGES_VT_EPIC_NONE)
        vt_heap_insert(p, slot);
    else
        vt_heap_fix(p, slot);
}

void ages_vt_epic_pool_lock(ages_vt_epic_pool* p, uint32_t slot)
{
    ages_vt_epic_slot* s = &p->slots[slot].s;
    if (!(s->flags & AGES_VT_EPIC_SLOT_USED) || (s->flags & AGES_VT_EPIC_SLOT_LOCKED))
        return;
    s->flags |= AGES_VT_EPIC_SLOT_LOCKED;
    p->num_locked++;
    vt_heap_remove(p, slot);
}

void ages_vt_epic_pool_unlock(ages_vt_epic_pool* p, uint32_t frame, uint32_t slot)
{
    ages_vt_epic_slot* s = &p->slots[slot].s;
    if (!(s->flags & AGES_VT_EPIC_SLOT_LOCKED))
        return;
    s->flags &= ~AGES_VT_EPIC_SLOT_LOCKED;
    s->last_frame = frame;
    p->num_locked--;
    vt_heap_insert(p, slot);
}

void ages_vt_epic_pool_touch(ages_vt_epic_pool* p, uint32_t frame, uint32_t slot)
{
    ages_vt_epic_slot* s = &p->slots[slot].s;
    if (!(s->flags & AGES_VT_EPIC_SLOT_USED))
        return;
    s->last_frame = frame;
    vt_heap_fix(p, slot);
}

uint32_t ages_vt_epic_pool_find(const ages_vt_epic_pool* p, uint32_t owner, uint32_t vaddress, uint32_t level)
{
    uint32_t i = p->hash[vt_hash_of(p, owner, vaddress, level)];
    while (i != AGES_VT_EPIC_NONE) {
        const ages_vt_epic_slot* s = &p->slots[i].s;
        if (s->owner == owner && s->vaddress == vaddress && s->level == level)
            return i;
        i = p->slots[i].hash_next;
    }
    return AGES_VT_EPIC_NONE;
}

uint32_t ages_vt_epic_pool_find_nearest(const ages_vt_epic_pool* p, uint32_t owner, uint32_t vaddress,
                                        uint32_t level, uint32_t max_level, uint32_t* out_level)
{
    uint32_t l;
    for (l = level; l <= max_level; ++l) {
        uint32_t aligned = vaddress & ~((1u << (2u * l)) - 1u);
        uint32_t slot = ages_vt_epic_pool_find(p, owner, aligned, l);
        if (slot != AGES_VT_EPIC_NONE) {
            *out_level = l;
            return slot;
        }
    }
    *out_level = max_level;
    return AGES_VT_EPIC_NONE;
}

void ages_vt_epic_pool_get(const ages_vt_epic_pool* p, uint32_t slot, ages_vt_epic_slot* out)
{
    if (slot < p->num)
        *out = p->slots[slot].s;
    else
        memset(out, 0, sizeof(*out));
}

void ages_vt_epic_pool_set_flags(ages_vt_epic_pool* p, uint32_t slot, uint32_t set, uint32_t clear)
{
    const uint32_t allowed = AGES_VT_EPIC_SLOT_DIRTY | AGES_VT_EPIC_SLOT_DIRTY_HIGH;
    ages_vt_epic_slot* s;
    if (slot == 0 || slot >= p->num)
        return;
    s = &p->slots[slot].s;
    if (s->flags & AGES_VT_EPIC_SLOT_USED)
        s->flags = (s->flags & ~(clear & allowed)) | (set & allowed);
}

ages_result ages_vt_epic_pool_restore(ages_vt_epic_pool* p, uint32_t slot, const ages_vt_epic_slot* in)
{
    ages_vt_epic_slot* s;
    int locked = (in->flags & AGES_VT_EPIC_SLOT_LOCKED) != 0;
    if (slot == 0 || slot >= p->num || !(in->flags & AGES_VT_EPIC_SLOT_USED) || in->level >= AGES_VT_MAX_LEVELS)
        return AGES_ERR_CORRUPT_DATA;
    s = &p->slots[slot].s;
    if ((s->flags & AGES_VT_EPIC_SLOT_USED) ||
        ages_vt_epic_pool_find(p, in->owner, in->vaddress, in->level) != AGES_VT_EPIC_NONE)
        return AGES_ERR_CORRUPT_DATA;
    *s = *in;
    s->flags = in->flags & (AGES_VT_EPIC_SLOT_USED | AGES_VT_EPIC_SLOT_DIRTY | AGES_VT_EPIC_SLOT_DIRTY_HIGH);
    vt_hash_add(p, slot);
    p->num_used++;
    vt_heap_fix(p, slot);
    if (locked)
        ages_vt_epic_pool_lock(p, slot);
    return AGES_OK;
}

uint32_t ages_vt_epic_pool_num_slots(const ages_vt_epic_pool* p) { return p->num - 1u; }
uint32_t ages_vt_epic_pool_num_used(const ages_vt_epic_pool* p) { return p->num_used; }
uint32_t ages_vt_epic_pool_num_locked(const ages_vt_epic_pool* p) { return p->num_locked; }

uint32_t ages_vt_epic_pool_num_visible(const ages_vt_epic_pool* p, uint32_t since_frame)
{
    uint32_t i, n = 0;
    for (i = 1; i < p->num; ++i) {
        const ages_vt_epic_slot* s = &p->slots[i].s;
        if ((s->flags & AGES_VT_EPIC_SLOT_USED) &&
            ((s->flags & AGES_VT_EPIC_SLOT_LOCKED) || s->last_frame >= since_frame))
            ++n;
    }
    return n;
}
