// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VT/VirtualTextureSystem.cpp (GatherRequestsTask,
//             SubmitThrottledRequests, SubmitRequestsFromLocalTileRequests, SubmitRequests,
//             GetContinuousUpdatesToProduce, FlushCache),
//           Engine/Source/Runtime/Renderer/Private/VT/UniquePageList.h and UniqueRequestList.h,
//           Engine/Source/Runtime/Renderer/Private/VT/VirtualTextureShared.h (FVTRequestPriority),
//           Engine/Source/Runtime/Renderer/Private/VT/TexturePagePool.cpp (EvictPages)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* One frame of virtual texturing on the CPU: which pages the feedback asked
 * for, which of them to load into which slot, and what to map. Changed from UE:
 * one thread; one layer group; fixed-size lists; continuous updates are taken
 * in turn instead of at random, so a frame is a function of its inputs. */

#include <stdlib.h>
#include <string.h>

#include "ages/epic/ages_vt_epic.h"

#define VT_MAX_FEEDBACK 8192u               /* unique pages per frame */
#define VT_MAX_LOADS    (2u * VT_MAX_FEEDBACK)  /* each may add a prefetch */
#define VT_MAX_DIRTY    4096u

typedef struct vt_item {
    uint64_t key;                           /* table << 48 | level << 32 | vaddress */
    uint32_t count;
    uint32_t sort;                          /* producer priority while sorting */
} vt_item;

typedef struct vt_set {
    vt_item* items;
    uint32_t* hash;                         /* item index + 1; 0 = empty; open addressing */
    uint32_t count, capacity, mask;
} vt_set;

typedef struct vt_dirty {
    uint32_t table_id, slot, level, priority, high;
} vt_dirty;

struct ages_vt_epic_requests {
    const ages_host_api* host;
    vt_set feedback;
    vt_set loads;
    vt_dirty* dirty;
    uint64_t* continuous;                   /* keys of resident pages that may be refreshed */
    uint32_t continuous_count;
};

static uint64_t vt_make_key(uint32_t table_id, uint32_t level, uint32_t vaddress)
{
    return ((uint64_t)table_id << 48) | ((uint64_t)level << 32) | vaddress;
}

static void vt_set_clear(vt_set* s)
{
    s->count = 0;
    memset(s->hash, 0, (size_t)(s->mask + 1u) * 4u);
}

static ages_result vt_set_add(vt_set* s, uint64_t key, uint32_t count)
{
    uint32_t i = (uint32_t)((key * 0x9E3779B97F4A7C15ull) >> 40) & s->mask;
    for (;;) {
        uint32_t at = s->hash[i];
        if (at == 0)
            break;
        if (s->items[at - 1u].key == key) {
            uint32_t c = s->items[at - 1u].count + count;
            s->items[at - 1u].count = c < count ? 0xFFFFFFFFu : c;
            return AGES_OK;
        }
        i = (i + 1u) & s->mask;
    }
    if (s->count == s->capacity)
        return AGES_ERR_BUFFER_TOO_SMALL;
    s->items[s->count].key = key;
    s->items[s->count].count = count;
    s->items[s->count].sort = 0;
    s->hash[i] = ++s->count;
    return AGES_OK;
}

static int vt_set_create(const ages_host_api* host, vt_set* s, uint32_t capacity)
{
    s->capacity = capacity;
    s->mask = capacity * 2u - 1u;           /* capacity is a power of two */
    s->items = (vt_item*)host->mem_alloc(host->user, (uint64_t)capacity * sizeof(vt_item), 8, AGES_MEM_GENERAL);
    s->hash = (uint32_t*)host->mem_alloc(host->user, (uint64_t)capacity * 2u * 4u, 8, AGES_MEM_GENERAL);
    if (!s->items || !s->hash)
        return 0;
    vt_set_clear(s);
    return 1;
}

ages_result ages_vt_epic_requests_create(const ages_host_api* host, ages_vt_epic_requests** out)
{
    ages_vt_epic_requests* r;
    *out = 0;
    r = (ages_vt_epic_requests*)host->mem_alloc(host->user, sizeof(*r), 8, AGES_MEM_GENERAL);
    if (!r)
        return AGES_ERR_OUT_OF_MEMORY;
    memset(r, 0, sizeof(*r));
    r->host = host;
    r->dirty = (vt_dirty*)host->mem_alloc(host->user, VT_MAX_DIRTY * sizeof(vt_dirty), 8, AGES_MEM_GENERAL);
    r->continuous = (uint64_t*)host->mem_alloc(host->user, VT_MAX_FEEDBACK * 8u, 8, AGES_MEM_GENERAL);
    if (!r->dirty || !r->continuous || !vt_set_create(host, &r->feedback, VT_MAX_FEEDBACK) ||
        !vt_set_create(host, &r->loads, VT_MAX_LOADS)) {
        ages_vt_epic_requests_destroy(r);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    *out = r;
    return AGES_OK;
}

void ages_vt_epic_requests_destroy(ages_vt_epic_requests* r)
{
    const ages_host_api* host;
    void* blocks[6];
    uint32_t i;
    if (!r)
        return;
    host = r->host;
    blocks[0] = r->feedback.items;
    blocks[1] = r->feedback.hash;
    blocks[2] = r->loads.items;
    blocks[3] = r->loads.hash;
    blocks[4] = r->dirty;
    blocks[5] = r->continuous;
    for (i = 0; i < 6; ++i)
        if (blocks[i])
            host->mem_free(host->user, blocks[i]);
    host->mem_free(host->user, r);
}

void ages_vt_epic_requests_clear(ages_vt_epic_requests* r)
{
    vt_set_clear(&r->feedback);
    vt_set_clear(&r->loads);
    r->continuous_count = 0;
}

ages_result ages_vt_epic_requests_add(ages_vt_epic_requests* r, uint32_t table_id, uint32_t x, uint32_t y,
                                      uint32_t level, uint32_t count)
{
    uint32_t vaddress;
    if (table_id >= AGES_VT_MAX_TEXTURES || level >= AGES_VT_MAX_LEVELS ||
        x >= (AGES_VT_MAX_SIZE_IN_PAGES >> level) + 1u || y >= (AGES_VT_MAX_SIZE_IN_PAGES >> level) + 1u)
        return AGES_ERR_INVALID_ARG;
    vaddress = ages_vt_epic_morton(x << level, y << level);
    return vt_set_add(&r->feedback, vt_make_key(table_id, level, vaddress), count);
}

uint32_t ages_vt_epic_requests_add_words(ages_vt_epic_requests* r, const ages_vt_epic_texture* textures,
                                         const uint32_t* words, uint32_t count, uint64_t frame_rendered)
{
    uint32_t i, invalid = 0, run = 0, word = AGES_VT_FEEDBACK_EMPTY;
    /* Neighbouring pixels usually name the same page: add each run once. */
    for (i = 0; i <= count; ++i) {
        uint32_t next = i < count ? words[i] : AGES_VT_FEEDBACK_EMPTY;
        if (i < count && next == word) {
            ++run;
            continue;
        }
        if (word != AGES_VT_FEEDBACK_EMPTY && run) {
            uint32_t id = word >> 28;
            uint32_t biased = (word >> 24) & 0xfu;
            uint32_t level = biased > AGES_VT_FEEDBACK_LEVEL_BIAS ? biased - AGES_VT_FEEDBACK_LEVEL_BIAS : 0u;
            uint32_t x = word & 0xfffu, y = (word >> 12) & 0xfffu;
            const ages_vt_epic_texture* t = &textures[id];
            if (t->map && frame_rendered >= t->created_frame && level <= t->max_level &&
                (x << level) < t->width_in_pages && (y << level) < t->height_in_pages)
                (void)ages_vt_epic_requests_add(r, id, x, y, level, run);
            else
                invalid += run;
        }
        word = next;
        run = 1;
    }
    return invalid;
}

/* ---- helpers on textures ------------------------------------------------- */

static uint32_t vt_ptile(const ages_vt_epic_texture* t, uint32_t slot)
{
    return (slot % t->pool_width) | ((slot / t->pool_width) << 8);
}

/* Takes a slot for a page, unmaps what it held and maps the page. */
static uint32_t vt_load_page(ages_vt_epic_texture textures[AGES_VT_MAX_TEXTURES], uint32_t table_id,
                             uint32_t frame, uint32_t vaddress, uint32_t level, int locked)
{
    ages_vt_epic_texture* t = &textures[table_id];
    ages_vt_epic_slot evicted;
    uint32_t slot = ages_vt_epic_pool_alloc(t->pool, frame, table_id, vaddress, level, locked, &evicted);
    if (slot == AGES_VT_EPIC_NONE)
        return slot;
    if ((evicted.flags & AGES_VT_EPIC_SLOT_USED) && evicted.owner < AGES_VT_MAX_TEXTURES &&
        textures[evicted.owner].map)
        ages_vt_epic_map_clear(textures[evicted.owner].map, evicted.vaddress, evicted.level);
    if (ages_vt_epic_map_set(t->map, vaddress, level, vt_ptile(t, slot)) != AGES_OK) {
        ages_vt_epic_pool_free(t->pool, slot);
        return AGES_VT_EPIC_NONE;
    }
    return slot;
}

typedef struct vt_output {
    ages_vt_epic_produced* pages;
    uint32_t count, capacity;
} vt_output;

static void vt_produce(vt_output* out, const ages_vt_epic_texture* t, uint32_t table_id, uint32_t slot,
                       uint32_t vaddress, uint32_t level, uint32_t flags)
{
    ages_vt_epic_produced* p = &out->pages[out->count++];
    p->table_id = table_id;
    p->slot = slot;
    p->vaddress = vaddress;
    p->level = level;
    p->priority = t->priority;
    p->flags = flags;
}

/* ---- gather (GatherRequestsTask) ----------------------------------------- */

static void vt_gather(ages_vt_epic_requests* r, ages_vt_epic_texture textures[AGES_VT_MAX_TEXTURES],
                      const ages_vt_quality* quality, uint32_t frame, ages_vt_epic_stats* stats)
{
    uint32_t i;
    for (i = 0; i < r->feedback.count; ++i) {
        const vt_item* item = &r->feedback.items[i];
        uint32_t table_id = (uint32_t)(item->key >> 48);
        uint32_t level = (uint32_t)(item->key >> 32) & 0xffffu;
        uint32_t vaddress = (uint32_t)item->key;
        ages_vt_epic_texture* t = &textures[table_id];
        uint32_t slot, found, prefetch;
        if (!t->map || level > t->max_level)
            continue;
        ++stats->requested;
        slot = ages_vt_epic_pool_find(t->pool, table_id, vaddress, level);
        if (slot != AGES_VT_EPIC_NONE) {
            ages_vt_epic_pool_touch(t->pool, frame, slot);
            ++stats->resident;
            if (t->flags & AGES_VT_TEXTURE_CONTINUOUS_UPDATE)
                r->continuous[r->continuous_count++] = item->key;
            continue;
        }
        if (!t->root_mapped)
            continue;   /* locked pages first */
        /* The nearest resident ancestor is what is shown meanwhile. */
        slot = ages_vt_epic_pool_find_nearest(t->pool, table_id, vaddress, level, t->max_level, &found);
        if (slot != AGES_VT_EPIC_NONE)
            ages_vt_epic_pool_touch(t->pool, frame, slot);
        /* Prefetch a page one or two levels finer than that on the way. */
        prefetch = found - (found < 2u ? found : 2u);
        if ((quality->flags & AGES_VT_QUALITY_PREFETCH) && prefetch > level)
            (void)vt_set_add(&r->loads,
                             vt_make_key(table_id, prefetch, vaddress & ~((1u << (2u * prefetch)) - 1u)),
                             item->count);
        (void)vt_set_add(&r->loads, item->key, item->count);
    }
}

/* ---- priorities ---------------------------------------------------------- */

/* Producer priority first, then requests x (1 + level): coarse pages first. */
static int vt_compare_loads(const void* pa, const void* pb)
{
    const vt_item* a = (const vt_item*)pa;
    const vt_item* b = (const vt_item*)pb;
    uint64_t wa, wb;
    if (a->sort != b->sort)
        return a->sort > b->sort ? -1 : 1;
    wa = (uint64_t)a->count * (1u + ((uint32_t)(a->key >> 32) & 0xffffu));
    wb = (uint64_t)b->count * (1u + ((uint32_t)(b->key >> 32) & 0xffffu));
    if (wa != wb)
        return wa > wb ? -1 : 1;
    return a->key > b->key ? -1 : a->key < b->key ? 1 : 0;
}

static int vt_compare_dirty(const void* pa, const void* pb)
{
    const vt_dirty* a = (const vt_dirty*)pa;
    const vt_dirty* b = (const vt_dirty*)pb;
    if (a->priority != b->priority)
        return a->priority > b->priority ? -1 : 1;
    if (a->high != b->high)
        return a->high > b->high ? -1 : 1;
    if (a->level != b->level)
        return a->level > b->level ? -1 : 1;
    if (a->table_id != b->table_id)
        return a->table_id < b->table_id ? -1 : 1;
    return a->slot < b->slot ? -1 : a->slot > b->slot ? 1 : 0;
}

/* ---- submit -------------------------------------------------------------- */

static void vt_locked_pages(ages_vt_epic_texture textures[AGES_VT_MAX_TEXTURES], uint32_t table_id,
                            uint32_t frame, vt_output* out, ages_vt_epic_stats* stats)
{
    ages_vt_epic_texture* t = &textures[table_id];
    uint32_t level = t->max_level;
    uint32_t span = 1u << level;
    uint32_t roots_x = (t->width_in_pages + span - 1u) >> level;
    uint32_t roots_y = (t->height_in_pages + span - 1u) >> level;
    uint32_t x, y, missing = 0;
    for (y = 0; y < roots_y; ++y) {
        for (x = 0; x < roots_x; ++x) {
            uint32_t vaddress = ages_vt_epic_morton(x << level, y << level);
            uint32_t slot = ages_vt_epic_pool_find(t->pool, table_id, vaddress, level);
            if (slot != AGES_VT_EPIC_NONE) {
                ages_vt_epic_pool_lock(t->pool, slot);
                continue;
            }
            if (out->count == out->capacity) {
                ++stats->throttled;
                ++missing;
                continue;
            }
            slot = ages_vt_epic_pool_any_free(t->pool, frame, 0)
                       ? vt_load_page(textures, table_id, frame, vaddress, level, 1)
                       : AGES_VT_EPIC_NONE;
            if (slot == AGES_VT_EPIC_NONE) {
                ++stats->failed;
                ++missing;
                continue;
            }
            vt_produce(out, t, table_id, slot, vaddress, level, AGES_VT_PAGE_LOCKED);
        }
    }
    t->root_mapped = missing == 0;
}

static uint32_t vt_collect_dirty(ages_vt_epic_requests* r,
                                 const ages_vt_epic_texture textures[AGES_VT_MAX_TEXTURES])
{
    uint32_t count = 0, pass, i, j;
    for (pass = 0; pass < 2; ++pass) {      /* high priority ones first, so they always fit */
        for (i = 0; i < AGES_VT_MAX_TEXTURES; ++i) {
            const ages_vt_epic_pool* pool = textures[i].map ? textures[i].pool : 0;
            uint32_t slots;
            for (j = 0; pool && j < i; ++j)
                if (textures[j].map && textures[j].pool == pool)
                    pool = 0;               /* already scanned */
            if (!pool)
                continue;
            slots = ages_vt_epic_pool_num_slots(pool);
            for (j = 1; j <= slots && count < VT_MAX_DIRTY; ++j) {
                ages_vt_epic_slot s;
                uint32_t high;
                ages_vt_epic_pool_get(pool, j, &s);
                if (!(s.flags & AGES_VT_EPIC_SLOT_USED) || !(s.flags & AGES_VT_EPIC_SLOT_DIRTY) ||
                    s.owner >= AGES_VT_MAX_TEXTURES || !textures[s.owner].map)
                    continue;
                high = (s.flags & AGES_VT_EPIC_SLOT_DIRTY_HIGH) != 0;
                if (high != (pass == 0))
                    continue;
                r->dirty[count].table_id = s.owner;
                r->dirty[count].slot = j;
                r->dirty[count].level = s.level;
                r->dirty[count].priority = textures[s.owner].priority;
                r->dirty[count].high = high;
                ++count;
            }
        }
    }
    return count;
}

static int vt_already_produced(const vt_output* out, const ages_vt_epic_texture* textures,
                               const ages_vt_epic_pool* pool, uint32_t slot)
{
    uint32_t i;
    for (i = 0; i < out->count; ++i)
        if (out->pages[i].slot == slot && textures[out->pages[i].table_id].pool == pool)
            return 1;
    return 0;
}

static void vt_continuous(ages_vt_epic_requests* r, ages_vt_epic_texture textures[AGES_VT_MAX_TEXTURES],
                          uint32_t frame, uint32_t budget, vt_output* out)
{
    uint32_t step;
    for (step = 0; step < AGES_VT_MAX_TEXTURES && budget && out->count < out->capacity; ++step) {
        uint32_t table_id = (frame + step) % AGES_VT_MAX_TEXTURES;   /* textures take turns */
        ages_vt_epic_texture* t = &textures[table_id];
        uint32_t i, n = 0, tried;
        if (!t->map)
            continue;
        for (i = 0; i < r->continuous_count; ++i)
            n += (uint32_t)(r->continuous[i] >> 48) == table_id;
        for (tried = 0; tried < n && budget && out->count < out->capacity; ++tried) {
            uint32_t want = t->continuous_cursor % n, seen = 0;
            ++t->continuous_cursor;
            for (i = 0; i < r->continuous_count; ++i) {
                uint32_t level, vaddress, slot;
                if ((uint32_t)(r->continuous[i] >> 48) != table_id || seen++ != want)
                    continue;
                level = (uint32_t)(r->continuous[i] >> 32) & 0xffffu;
                vaddress = (uint32_t)r->continuous[i];
                slot = ages_vt_epic_pool_find(t->pool, table_id, vaddress, level);
                if (slot != AGES_VT_EPIC_NONE && !vt_already_produced(out, textures, t->pool, slot)) {
                    ages_vt_epic_slot s;
                    ages_vt_epic_pool_get(t->pool, slot, &s);
                    vt_produce(out, t, table_id, slot, vaddress, level,
                               AGES_VT_PAGE_CONTINUOUS |
                                   ((s.flags & AGES_VT_EPIC_SLOT_LOCKED) ? AGES_VT_PAGE_LOCKED : 0u));
                    --budget;
                }
                break;
            }
        }
    }
}

uint32_t ages_vt_epic_update(ages_vt_epic_requests* r, ages_vt_epic_texture textures[AGES_VT_MAX_TEXTURES],
                             const ages_vt_quality* quality, uint32_t frame, uint32_t frame_flags,
                             ages_vt_epic_produced* pages, uint32_t capacity, ages_vt_epic_stats* stats)
{
    const int editor = (frame_flags & AGES_VT_FRAME_EDITOR_BUDGETS) != 0;
    const int unthrottled = (frame_flags & AGES_VT_FRAME_UNTHROTTLED) != 0;
    uint32_t uploads = unthrottled ? 0xFFFFFFFFu
                       : editor ? quality->max_uploads_per_frame_editor : quality->max_uploads_per_frame;
    const uint32_t produced_max = unthrottled ? 0xFFFFFFFFu
                                  : editor ? quality->max_pages_produced_per_frame_editor
                                           : quality->max_pages_produced_per_frame;
    uint32_t continuous = editor ? quality->max_continuous_updates_editor : quality->max_continuous_updates;
    uint32_t i, dirty_count, loaded = 0, used;
    vt_output out;
    out.pages = pages;
    out.count = 0;
    out.capacity = capacity;
    memset(stats, 0, sizeof(*stats));
    vt_set_clear(&r->loads);
    r->continuous_count = 0;

    /* Mark everything in use before anything can be replaced. */
    vt_gather(r, textures, quality, frame, stats);

    if (!(frame_flags & AGES_VT_FRAME_PRODUCER_NOT_READY)) {
        /* Locked pages ignore the budgets but count against the upload one. */
        for (i = 0; i < AGES_VT_MAX_TEXTURES; ++i)
            if (textures[i].map && !textures[i].root_mapped)
                vt_locked_pages(textures, i, frame, &out, stats);

        /* Invalidated pages that are still shown. */
        dirty_count = vt_collect_dirty(r, textures);
        if (dirty_count > 1)
            qsort(r->dirty, dirty_count, sizeof(vt_dirty), vt_compare_dirty);
        for (i = 0; i < dirty_count; ++i) {
            const vt_dirty* d = &r->dirty[i];
            ages_vt_epic_texture* t = &textures[d->table_id];
            ages_vt_epic_slot s;
            if (i >= uploads || out.count == out.capacity) {
                stats->throttled += dirty_count - i;
                break;
            }
            ages_vt_epic_pool_get(t->pool, d->slot, &s);
            ages_vt_epic_pool_set_flags(t->pool, d->slot, 0,
                                        AGES_VT_EPIC_SLOT_DIRTY | AGES_VT_EPIC_SLOT_DIRTY_HIGH);
            ages_vt_epic_pool_touch(t->pool, frame, d->slot);
            vt_produce(&out, t, d->table_id, d->slot, s.vaddress, s.level,
                       (s.flags & AGES_VT_EPIC_SLOT_LOCKED) ? AGES_VT_PAGE_LOCKED : 0u);
        }
        used = out.count;   /* locked and dirty pages both came out of this budget */
        uploads = uploads > used ? uploads - used : 0u;

        /* New pages, most wanted first. */
        for (i = 0; i < r->loads.count; ++i) {
            vt_item* item = &r->loads.items[i];
            item->sort = (quality->flags & AGES_VT_QUALITY_SORT_BY_PRIORITY)
                             ? textures[item->key >> 48].priority : 0u;
        }
        if (r->loads.count > 1)
            qsort(r->loads.items, r->loads.count, sizeof(vt_item), vt_compare_loads);
        /* the hash is stale after sorting; it is cleared before its next use */
        for (i = 0; i < r->loads.count; ++i) {
            const vt_item* item = &r->loads.items[i];
            uint32_t table_id = (uint32_t)(item->key >> 48);
            uint32_t level = (uint32_t)(item->key >> 32) & 0xffffu;
            uint32_t vaddress = (uint32_t)item->key;
            ages_vt_epic_texture* t = &textures[table_id];
            uint32_t slot;
            if (loaded >= uploads || loaded >= produced_max || out.count == out.capacity) {
                stats->throttled += r->loads.count - i;
                break;
            }
            if (!ages_vt_epic_pool_any_free(t->pool, frame, quality->page_free_threshold)) {
                ++stats->failed;
                continue;
            }
            slot = vt_load_page(textures, table_id, frame, vaddress, level, 0);
            if (slot == AGES_VT_EPIC_NONE) {
                ++stats->failed;
                continue;
            }
            vt_produce(&out, t, table_id, slot, vaddress, level, 0);
            ++loaded;
        }
        uploads = uploads > loaded ? uploads - loaded : 0u;

        /* Refresh resident pages with what is left. */
        if (continuous > uploads)
            continuous = uploads;
        if (continuous && r->continuous_count)
            vt_continuous(r, textures, frame, continuous, &out);
    }

    stats->produced = out.count;
    ages_vt_epic_requests_clear(r);
    return out.count;
}

/* ---- removal ------------------------------------------------------------- */

void ages_vt_epic_discard(ages_vt_epic_texture* t, uint32_t slot)
{
    ages_vt_epic_slot s;
    ages_vt_epic_pool_get(t->pool, slot, &s);
    if (!(s.flags & AGES_VT_EPIC_SLOT_USED))
        return;
    ages_vt_epic_map_clear(t->map, s.vaddress, s.level);
    ages_vt_epic_pool_free(t->pool, slot);
    if (s.flags & AGES_VT_EPIC_SLOT_LOCKED)
        t->root_mapped = 0;
}

void ages_vt_epic_invalidate(ages_vt_epic_texture* t, uint32_t table_id, uint32_t frame, uint32_t keep_frames,
                             uint32_t tile_size, uint32_t tile_border, const uint32_t texels[4], uint32_t priority)
{
    uint32_t keep_since = frame > keep_frames ? frame - keep_frames : 0u;
    uint32_t i, slots = ages_vt_epic_pool_num_slots(t->pool);
    for (i = 1; i <= slots; ++i) {
        ages_vt_epic_slot s;
        int64_t x, y, size, border;
        ages_vt_epic_pool_get(t->pool, i, &s);
        if (!(s.flags & AGES_VT_EPIC_SLOT_USED) || s.owner != table_id)
            continue;
        x = (int64_t)ages_vt_epic_compact_bits(s.vaddress) * tile_size;
        y = (int64_t)ages_vt_epic_compact_bits(s.vaddress >> 1) * tile_size;
        size = (int64_t)tile_size << s.level;
        border = (int64_t)tile_border << s.level;
        if (x - border > (int64_t)texels[2] || (int64_t)texels[0] > x + size + border ||
            y - border > (int64_t)texels[3] || (int64_t)texels[1] > y + size + border)
            continue;
        if ((s.flags & AGES_VT_EPIC_SLOT_LOCKED) || s.last_frame >= keep_since) {
            ages_vt_epic_pool_set_flags(t->pool, i,
                                        AGES_VT_EPIC_SLOT_DIRTY |
                                            (priority == AGES_VT_INVALIDATE_HIGH ? AGES_VT_EPIC_SLOT_DIRTY_HIGH : 0u),
                                        0);
        } else {
            ages_vt_epic_map_clear(t->map, s.vaddress, s.level);
            ages_vt_epic_pool_free(t->pool, i);
        }
    }
}

void ages_vt_epic_evict_texture(ages_vt_epic_texture* t, uint32_t table_id)
{
    uint32_t i, slots = ages_vt_epic_pool_num_slots(t->pool);
    for (i = 1; i <= slots; ++i) {
        ages_vt_epic_slot s;
        ages_vt_epic_pool_get(t->pool, i, &s);
        if (!(s.flags & AGES_VT_EPIC_SLOT_USED) || s.owner != table_id)
            continue;
        ages_vt_epic_map_clear(t->map, s.vaddress, s.level);
        ages_vt_epic_pool_free(t->pool, i);
    }
    ages_vt_epic_map_mark_all(t->map);
    t->root_mapped = 0;
    t->continuous_cursor = 0;
}
