// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VT/TexturePagePool.cpp and TexturePagePool.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* Shared physical page pool: which page of which owner each store slot holds,
 * with least-recently-used replacement and optional per-domain budgets. Changed
 * from UE: page mappings live with the caller (the caller unmaps what alloc
 * evicts), owners are integer ids, domains share one pool, and all storage is
 * sized at creation. */

#include <stdlib.h>
#include <string.h>

#include "ages/epic/ages_pagepool.h"

#define NONE AGES_PAGEPOOL_NONE
#define DOM(flags) AGES_PAGEPOOL_FLAGS_DOMAIN(flags)

typedef struct pp_slot {
    ages_pagepool_slot s;
    uint32_t hash_next;   /* NONE ends a chain */
    uint32_t heap_index;  /* NONE: not in the heap (locked, or slot 0) */
} pp_slot;

struct ages_pagepool {
    const ages_host_api* host;
    uint32_t num;         /* slots including the reserved slot 0 */
    uint32_t num_used;
    uint32_t num_locked;
    uint32_t heap_count;
    uint32_t hash_mask;
    uint32_t any_min;     /* some domain has a reserved minimum */
    uint32_t dom_used[AGES_PAGEPOOL_MAX_DOMAINS];
    uint32_t dom_locked[AGES_PAGEPOOL_MAX_DOMAINS];
    uint32_t dom_min[AGES_PAGEPOOL_MAX_DOMAINS];
    uint32_t dom_max[AGES_PAGEPOOL_MAX_DOMAINS];
    pp_slot* slots;
    uint32_t* heap;       /* min-heap of slot indices: top = next to be replaced */
    uint32_t* hash;
};

/* Oldest first; among equal frames the finer level first, so that a parent is
 * not replaced before its children. */
static uint64_t pp_key(const ages_pagepool* p, uint32_t slot)
{
    const ages_pagepool_slot* s = &p->slots[slot].s;
    if (!(s->flags & AGES_PAGEPOOL_SLOT_USED))
        return 0;
    return ((uint64_t)s->last_frame << 4) + (s->level & 0xfu);
}

static int pp_less(const ages_pagepool* p, uint32_t a, uint32_t b)
{
    uint64_t ka = pp_key(p, a), kb = pp_key(p, b);
    return ka != kb ? ka < kb : a < b;
}

static void pp_heap_put(ages_pagepool* p, uint32_t at, uint32_t slot)
{
    p->heap[at] = slot;
    p->slots[slot].heap_index = at;
}

static void pp_heap_up(ages_pagepool* p, uint32_t at)
{
    uint32_t slot = p->heap[at];
    while (at > 0) {
        uint32_t parent = (at - 1u) / 2u;
        if (!pp_less(p, slot, p->heap[parent]))
            break;
        pp_heap_put(p, at, p->heap[parent]);
        at = parent;
    }
    pp_heap_put(p, at, slot);
}

static void pp_heap_down(ages_pagepool* p, uint32_t at)
{
    uint32_t slot = p->heap[at];
    for (;;) {
        uint32_t child = at * 2u + 1u;
        if (child >= p->heap_count)
            break;
        if (child + 1u < p->heap_count && pp_less(p, p->heap[child + 1u], p->heap[child]))
            ++child;
        if (!pp_less(p, p->heap[child], slot))
            break;
        pp_heap_put(p, at, p->heap[child]);
        at = child;
    }
    pp_heap_put(p, at, slot);
}

static void pp_heap_fix(ages_pagepool* p, uint32_t slot)
{
    uint32_t at = p->slots[slot].heap_index;
    if (at == NONE)
        return;
    pp_heap_up(p, at);
    pp_heap_down(p, p->slots[slot].heap_index);
}

static void pp_heap_insert(ages_pagepool* p, uint32_t slot)
{
    pp_heap_put(p, p->heap_count, slot);
    p->heap_count++;
    pp_heap_up(p, p->heap_count - 1u);
}

static void pp_heap_remove(ages_pagepool* p, uint32_t slot)
{
    uint32_t at = p->slots[slot].heap_index;
    if (at == NONE)
        return;
    p->slots[slot].heap_index = NONE;
    p->heap_count--;
    if (at != p->heap_count) {
        uint32_t moved = p->heap[p->heap_count];
        pp_heap_put(p, at, moved);
        pp_heap_fix(p, moved);
    }
}

static uint32_t pp_hash_of(const ages_pagepool* p, uint32_t domain, uint32_t owner, uint32_t vaddress, uint32_t level)
{
    uint32_t h = vaddress * 2654435761u;
    h ^= (owner * 31u + level + domain * 40503u) * 2246822519u;
    h ^= h >> 15;
    return h & p->hash_mask;
}

static void pp_hash_add(ages_pagepool* p, uint32_t slot)
{
    const ages_pagepool_slot* s = &p->slots[slot].s;
    uint32_t b = pp_hash_of(p, DOM(s->flags), s->owner, s->vaddress, s->level);
    p->slots[slot].hash_next = p->hash[b];
    p->hash[b] = slot;
}

static void pp_hash_remove(ages_pagepool* p, uint32_t slot)
{
    const ages_pagepool_slot* s = &p->slots[slot].s;
    uint32_t* link = &p->hash[pp_hash_of(p, DOM(s->flags), s->owner, s->vaddress, s->level)];
    while (*link != NONE) {
        if (*link == slot) {
            *link = p->slots[slot].hash_next;
            break;
        }
        link = &p->slots[*link].hash_next;
    }
    p->slots[slot].hash_next = NONE;
}

ages_result ages_pagepool_create(const ages_host_api* host, uint32_t num_slots, ages_pagepool** out)
{
    ages_pagepool* p;
    uint32_t i, buckets = 1;
    *out = 0;
    if (num_slots < 2 || num_slots > AGES_PAGEPOOL_MAX_SLOTS)
        return AGES_ERR_INVALID_ARG;
    while (buckets < num_slots)
        buckets *= 2u;
    p = (ages_pagepool*)host->mem_alloc(host->user, sizeof(*p), 8, AGES_MEM_GENERAL);
    if (!p)
        return AGES_ERR_OUT_OF_MEMORY;
    memset(p, 0, sizeof(*p));
    p->host = host;
    p->num = num_slots;
    p->hash_mask = buckets - 1u;
    p->slots = (pp_slot*)host->mem_alloc(host->user, (uint64_t)num_slots * sizeof(pp_slot), 8, AGES_MEM_GENERAL);
    p->heap = (uint32_t*)host->mem_alloc(host->user, (uint64_t)num_slots * 4u, 8, AGES_MEM_GENERAL);
    p->hash = (uint32_t*)host->mem_alloc(host->user, (uint64_t)buckets * 4u, 8, AGES_MEM_GENERAL);
    if (!p->slots || !p->heap || !p->hash) {
        ages_pagepool_destroy(p);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    memset(p->slots, 0, (size_t)num_slots * sizeof(pp_slot));
    memset(p->hash, 0xff, (size_t)buckets * 4u);
    for (i = 0; i < num_slots; ++i) {
        p->slots[i].hash_next = NONE;
        p->slots[i].heap_index = NONE;
    }
    for (i = 1; i < num_slots; ++i)   /* slot 0 stays out: texel 0 means unmapped */
        pp_heap_insert(p, i);
    *out = p;
    return AGES_OK;
}

void ages_pagepool_destroy(ages_pagepool* p)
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

ages_result ages_pagepool_set_budget(ages_pagepool* p, uint32_t domain, uint32_t min_slots, uint32_t max_slots)
{
    uint32_t d, total = 0;
    if (domain >= AGES_PAGEPOOL_MAX_DOMAINS || (max_slots != 0 && min_slots > max_slots))
        return AGES_ERR_INVALID_ARG;
    for (d = 0; d < AGES_PAGEPOOL_MAX_DOMAINS; ++d)
        total += (d == domain) ? min_slots : p->dom_min[d];
    if (total > p->num - 1u)
        return AGES_ERR_INVALID_ARG;
    p->dom_min[domain] = min_slots;
    p->dom_max[domain] = max_slots;
    p->any_min = 0;
    for (d = 0; d < AGES_PAGEPOOL_MAX_DOMAINS; ++d)
        if (p->dom_min[d])
            p->any_min = 1;
    return AGES_OK;
}

/* The slot `domain` may take next, or NONE. Empty slots first, then the oldest
 * page of a domain that holds more than its minimum (or of `domain` itself). A
 * domain at its cap replaces its own oldest page. */
static uint32_t pp_victim(const ages_pagepool* p, uint32_t domain)
{
    uint32_t top, i, best = NONE;
    int capped = p->dom_max[domain] != 0 && p->dom_used[domain] >= p->dom_max[domain];
    if (p->heap_count == 0)
        return NONE;
    top = p->heap[0];
    if (!capped) {
        const ages_pagepool_slot* s = &p->slots[top].s;
        uint32_t d = DOM(s->flags);
        if (!(s->flags & AGES_PAGEPOOL_SLOT_USED) || !p->any_min || d == domain || p->dom_used[d] > p->dom_min[d])
            return top;
    }
    for (i = 0; i < p->heap_count; ++i) {
        uint32_t slot = p->heap[i];
        const ages_pagepool_slot* s = &p->slots[slot].s;
        uint32_t d = DOM(s->flags);
        int allowed;
        if (s->flags & AGES_PAGEPOOL_SLOT_USED)
            allowed = capped ? d == domain : (d == domain || p->dom_used[d] > p->dom_min[d]);
        else
            allowed = !capped;
        if (allowed && (best == NONE || pp_less(p, slot, best)))
            best = slot;
    }
    return best;
}

int ages_pagepool_any_free(const ages_pagepool* p, uint32_t domain, uint32_t frame, uint32_t threshold)
{
    const ages_pagepool_slot* s;
    uint32_t slot;
    if (domain >= AGES_PAGEPOOL_MAX_DOMAINS)
        return 0;
    slot = pp_victim(p, domain);
    if (slot == NONE)
        return 0;
    s = &p->slots[slot].s;
    if (!(s->flags & AGES_PAGEPOOL_SLOT_USED))
        return 1;
    return (uint64_t)s->last_frame + threshold < frame;
}

uint32_t ages_pagepool_alloc(ages_pagepool* p, uint32_t domain, uint32_t frame, uint32_t owner, uint32_t vaddress,
                             uint32_t level, int locked, ages_pagepool_slot* evicted)
{
    uint32_t slot;
    ages_pagepool_slot* s;
    memset(evicted, 0, sizeof(*evicted));
    if (domain >= AGES_PAGEPOOL_MAX_DOMAINS || level >= AGES_PAGEPOOL_MAX_LEVELS)
        return NONE;
    slot = pp_victim(p, domain);
    if (slot == NONE)
        return NONE;
    s = &p->slots[slot].s;
    if (s->flags & AGES_PAGEPOOL_SLOT_USED) {
        *evicted = *s;
        pp_hash_remove(p, slot);
        p->dom_used[DOM(s->flags)]--;
        p->num_used--;
    }
    s->owner = owner;
    s->vaddress = vaddress;
    s->level = level;
    s->last_frame = frame;
    s->flags = AGES_PAGEPOOL_SLOT_USED | (domain << AGES_PAGEPOOL_DOMAIN_SHIFT);
    pp_hash_add(p, slot);
    p->dom_used[domain]++;
    p->num_used++;
    if (locked)
        ages_pagepool_lock(p, slot);
    else
        pp_heap_fix(p, slot);
    return slot;
}

void ages_pagepool_free(ages_pagepool* p, uint32_t slot)
{
    ages_pagepool_slot* s;
    if (slot == 0 || slot >= p->num)
        return;
    s = &p->slots[slot].s;
    if (!(s->flags & AGES_PAGEPOOL_SLOT_USED))
        return;
    pp_hash_remove(p, slot);
    p->dom_used[DOM(s->flags)]--;
    p->num_used--;
    if (s->flags & AGES_PAGEPOOL_SLOT_LOCKED) {
        p->dom_locked[DOM(s->flags)]--;
        p->num_locked--;
    }
    memset(s, 0, sizeof(*s));
    if (p->slots[slot].heap_index == NONE)
        pp_heap_insert(p, slot);
    else
        pp_heap_fix(p, slot);
}

void ages_pagepool_lock(ages_pagepool* p, uint32_t slot)
{
    ages_pagepool_slot* s;
    if (slot >= p->num)
        return;
    s = &p->slots[slot].s;
    if (!(s->flags & AGES_PAGEPOOL_SLOT_USED) || (s->flags & AGES_PAGEPOOL_SLOT_LOCKED))
        return;
    s->flags |= AGES_PAGEPOOL_SLOT_LOCKED;
    p->dom_locked[DOM(s->flags)]++;
    p->num_locked++;
    pp_heap_remove(p, slot);
}

void ages_pagepool_unlock(ages_pagepool* p, uint32_t frame, uint32_t slot)
{
    ages_pagepool_slot* s;
    if (slot >= p->num)
        return;
    s = &p->slots[slot].s;
    if (!(s->flags & AGES_PAGEPOOL_SLOT_LOCKED))
        return;
    s->flags &= ~AGES_PAGEPOOL_SLOT_LOCKED;
    s->last_frame = frame;
    p->dom_locked[DOM(s->flags)]--;
    p->num_locked--;
    pp_heap_insert(p, slot);
}

void ages_pagepool_touch(ages_pagepool* p, uint32_t frame, uint32_t slot)
{
    ages_pagepool_slot* s;
    if (slot >= p->num)
        return;
    s = &p->slots[slot].s;
    if (!(s->flags & AGES_PAGEPOOL_SLOT_USED))
        return;
    s->last_frame = frame;
    pp_heap_fix(p, slot);
}

uint32_t ages_pagepool_find(const ages_pagepool* p, uint32_t domain, uint32_t owner, uint32_t vaddress, uint32_t level)
{
    uint32_t i;
    if (domain >= AGES_PAGEPOOL_MAX_DOMAINS)
        return NONE;
    i = p->hash[pp_hash_of(p, domain, owner, vaddress, level)];
    while (i != NONE) {
        const ages_pagepool_slot* s = &p->slots[i].s;
        if (s->owner == owner && s->vaddress == vaddress && s->level == level && DOM(s->flags) == domain)
            return i;
        i = p->slots[i].hash_next;
    }
    return NONE;
}

uint32_t ages_pagepool_find_nearest(const ages_pagepool* p, uint32_t domain, uint32_t owner, uint32_t vaddress,
                                    uint32_t level, uint32_t max_level, uint32_t* out_level)
{
    uint32_t l;
    for (l = level; l <= max_level; ++l) {
        uint32_t aligned = vaddress & ~((1u << (2u * l)) - 1u);
        uint32_t slot = ages_pagepool_find(p, domain, owner, aligned, l);
        if (slot != NONE) {
            *out_level = l;
            return slot;
        }
    }
    *out_level = max_level;
    return NONE;
}

void ages_pagepool_get(const ages_pagepool* p, uint32_t slot, ages_pagepool_slot* out)
{
    if (slot < p->num)
        *out = p->slots[slot].s;
    else
        memset(out, 0, sizeof(*out));
}

void ages_pagepool_set_flags(ages_pagepool* p, uint32_t slot, uint32_t set, uint32_t clear)
{
    const uint32_t allowed = AGES_PAGEPOOL_SLOT_DIRTY | AGES_PAGEPOOL_SLOT_DIRTY_HIGH;
    ages_pagepool_slot* s;
    if (slot == 0 || slot >= p->num)
        return;
    s = &p->slots[slot].s;
    if (s->flags & AGES_PAGEPOOL_SLOT_USED)
        s->flags = (s->flags & ~(clear & allowed)) | (set & allowed);
}

ages_result ages_pagepool_restore(ages_pagepool* p, uint32_t slot, const ages_pagepool_slot* in)
{
    ages_pagepool_slot* s;
    uint32_t domain = DOM(in->flags);
    int locked = (in->flags & AGES_PAGEPOOL_SLOT_LOCKED) != 0;
    if (slot == 0 || slot >= p->num || !(in->flags & AGES_PAGEPOOL_SLOT_USED) || in->level >= AGES_PAGEPOOL_MAX_LEVELS)
        return AGES_ERR_CORRUPT_DATA;
    s = &p->slots[slot].s;
    if ((s->flags & AGES_PAGEPOOL_SLOT_USED) ||
        ages_pagepool_find(p, domain, in->owner, in->vaddress, in->level) != NONE)
        return AGES_ERR_CORRUPT_DATA;
    *s = *in;
    s->flags = in->flags & (AGES_PAGEPOOL_SLOT_USED | AGES_PAGEPOOL_SLOT_DIRTY | AGES_PAGEPOOL_SLOT_DIRTY_HIGH |
                            AGES_PAGEPOOL_DOMAIN_MASK);
    pp_hash_add(p, slot);
    p->dom_used[domain]++;
    p->num_used++;
    pp_heap_fix(p, slot);
    if (locked)
        ages_pagepool_lock(p, slot);
    return AGES_OK;
}

uint32_t ages_pagepool_num_slots(const ages_pagepool* p) { return p->num - 1u; }
uint32_t ages_pagepool_num_used(const ages_pagepool* p) { return p->num_used; }
uint32_t ages_pagepool_num_locked(const ages_pagepool* p) { return p->num_locked; }
uint32_t ages_pagepool_domain_used(const ages_pagepool* p, uint32_t domain)
{
    return domain < AGES_PAGEPOOL_MAX_DOMAINS ? p->dom_used[domain] : 0;
}
uint32_t ages_pagepool_domain_locked(const ages_pagepool* p, uint32_t domain)
{
    return domain < AGES_PAGEPOOL_MAX_DOMAINS ? p->dom_locked[domain] : 0;
}

uint32_t ages_pagepool_num_visible(const ages_pagepool* p, uint32_t since_frame)
{
    uint32_t i, n = 0;
    for (i = 1; i < p->num; ++i) {
        const ages_pagepool_slot* s = &p->slots[i].s;
        if ((s->flags & AGES_PAGEPOOL_SLOT_USED) &&
            ((s->flags & AGES_PAGEPOOL_SLOT_LOCKED) || s->last_frame >= since_frame))
            ++n;
    }
    return n;
}

/* ---- frame planner ------------------------------------------------------ */

typedef struct pp_order {
    uint32_t priority;
    uint32_t index;
} pp_order;

static int pp_order_cmp(const void* a, const void* b)
{
    const pp_order* x = (const pp_order*)a;
    const pp_order* y = (const pp_order*)b;
    if (x->priority != y->priority)
        return x->priority > y->priority ? -1 : 1;
    return x->index < y->index ? -1 : (x->index > y->index ? 1 : 0);
}

ages_result ages_pagepool_plan_frame(ages_pagepool* p, uint32_t domain, uint32_t frame, uint32_t free_threshold,
                                     uint32_t max_loads, const ages_pagepool_request* requests, uint32_t request_count,
                                     ages_pagepool_load* out_loads, uint32_t load_capacity, ages_pagepool_plan* out_plan)
{
    pp_order* order = 0;
    uint32_t i, loads = 0, resident = 0, deferred = 0;
    if (!out_plan)
        return AGES_ERR_INVALID_ARG;
    memset(out_plan, 0, sizeof(*out_plan));
    if (domain >= AGES_PAGEPOOL_MAX_DOMAINS || (request_count && !requests) || (load_capacity && !out_loads))
        return AGES_ERR_INVALID_ARG;
    if (request_count == 0)
        return AGES_OK;
    order = (pp_order*)p->host->mem_alloc(p->host->user, (uint64_t)request_count * sizeof(pp_order), 8, AGES_MEM_GENERAL);
    if (!order)
        return AGES_ERR_OUT_OF_MEMORY;
    for (i = 0; i < request_count; ++i) {
        order[i].priority = requests[i].priority;
        order[i].index = i;
    }
    qsort(order, request_count, sizeof(pp_order), pp_order_cmp);
    /* Pass 1: resident pages stay alive before any load can pick a victim. */
    for (i = 0; i < request_count; ++i) {
        const ages_pagepool_request* r = &requests[i];
        uint32_t slot = r->level < AGES_PAGEPOOL_MAX_LEVELS ? ages_pagepool_find(p, domain, r->owner, r->vaddress, r->level) : NONE;
        if (slot != NONE) {
            ages_pagepool_touch(p, frame, slot);
            ++resident;
        }
    }
    /* Pass 2: best missing pages first. */
    for (i = 0; i < request_count; ++i) {
        const ages_pagepool_request* r = &requests[order[i].index];
        uint32_t slot;
        if (r->level >= AGES_PAGEPOOL_MAX_LEVELS)
            continue;
        if (ages_pagepool_find(p, domain, r->owner, r->vaddress, r->level) != NONE)
            continue;   /* resident, or listed twice and loaded just now */
        if (loads >= max_loads || loads >= load_capacity || !ages_pagepool_any_free(p, domain, frame, free_threshold)) {
            ++deferred;
            continue;
        }
        slot = ages_pagepool_alloc(p, domain, frame, r->owner, r->vaddress, r->level, 0, &out_loads[loads].evicted);
        if (slot == NONE) {
            ++deferred;
            continue;
        }
        out_loads[loads].request = order[i].index;
        out_loads[loads].slot = slot;
        ++loads;
    }
    p->host->mem_free(p->host->user, order);
    out_plan->resident = resident;
    out_plan->loads = loads;
    out_plan->deferred = deferred;
    return AGES_OK;
}
