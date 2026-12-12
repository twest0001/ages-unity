// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VT/TexturePageMap.cpp and TexturePageMap.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* Virtual page -> pool tile of one page table, and the page-table writes that
 * keep the GPU copy equal to "nearest mapped ancestor". Changed from UE: one
 * sorted array per level; writes are computed from the current state when they
 * are drained (so pending regions may overlap in any order); a region too large
 * for the output is split into its four children. */

#include <string.h>

#include "ages/epic/ages_vt_epic.h"

typedef struct vt_entry {
    uint32_t vaddress;
    uint32_t ptile;
} vt_entry;

typedef struct vt_level {
    vt_entry* items;      /* sorted by vaddress */
    uint32_t count, capacity;
} vt_level;

typedef struct vt_region {
    uint32_t vaddress;
    uint32_t level;
    uint32_t top_only;    /* write mip `level` only (the rest was split off) */
} vt_region;

struct ages_vt_epic_map {
    const ages_host_api* host;
    uint32_t width, height, max_level;
    uint32_t refresh;     /* next root page of a full refresh, or NONE */
    vt_region* pending;
    uint32_t pending_count, pending_capacity;
    vt_level levels[AGES_VT_MAX_LEVELS];
};

static void* vt_grow(const ages_host_api* host, void* old, uint32_t count, uint32_t* capacity, size_t stride)
{
    uint32_t cap = *capacity ? *capacity * 2u : 64u;
    void* p = host->mem_alloc(host->user, (uint64_t)cap * stride, 8, AGES_MEM_GENERAL);
    if (!p)
        return 0;
    if (count)
        memcpy(p, old, (size_t)count * stride);
    if (old)
        host->mem_free(host->user, old);
    *capacity = cap;
    return p;
}

static uint32_t vt_lower_bound(const vt_level* l, uint32_t vaddress)
{
    uint32_t lo = 0, hi = l->count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        if (l->items[mid].vaddress < vaddress)
            lo = mid + 1u;
        else
            hi = mid;
    }
    return lo;
}

ages_result ages_vt_epic_map_create(const ages_host_api* host, uint32_t width_in_pages, uint32_t height_in_pages,
                                    uint32_t max_level, ages_vt_epic_map** out)
{
    ages_vt_epic_map* m;
    *out = 0;
    if (max_level >= AGES_VT_MAX_LEVELS)
        return AGES_ERR_INVALID_ARG;
    m = (ages_vt_epic_map*)host->mem_alloc(host->user, sizeof(*m), 8, AGES_MEM_GENERAL);
    if (!m)
        return AGES_ERR_OUT_OF_MEMORY;
    memset(m, 0, sizeof(*m));
    m->host = host;
    m->width = width_in_pages;
    m->height = height_in_pages;
    m->max_level = max_level;
    ages_vt_epic_map_mark_all(m);   /* a new GPU table holds garbage until written */
    *out = m;
    return AGES_OK;
}

void ages_vt_epic_map_destroy(ages_vt_epic_map* m)
{
    uint32_t l;
    if (!m)
        return;
    for (l = 0; l < AGES_VT_MAX_LEVELS; ++l)
        if (m->levels[l].items)
            m->host->mem_free(m->host->user, m->levels[l].items);
    if (m->pending)
        m->host->mem_free(m->host->user, m->pending);
    m->host->mem_free(m->host->user, m);
}

static ages_result vt_push(ages_vt_epic_map* m, uint32_t vaddress, uint32_t level, uint32_t top_only)
{
    vt_region* r;
    if (m->pending_count == m->pending_capacity) {
        void* p = vt_grow(m->host, m->pending, m->pending_count, &m->pending_capacity, sizeof(vt_region));
        if (!p) {
            ages_vt_epic_map_mark_all(m);   /* cannot remember the region: rewrite everything */
            return AGES_ERR_OUT_OF_MEMORY;
        }
        m->pending = (vt_region*)p;
    }
    r = &m->pending[m->pending_count++];
    r->vaddress = vaddress;
    r->level = level;
    r->top_only = top_only;
    return AGES_OK;
}

ages_result ages_vt_epic_map_set(ages_vt_epic_map* m, uint32_t vaddress, uint32_t level, uint32_t ptile)
{
    vt_level* l;
    uint32_t i;
    if (level > m->max_level)
        return AGES_ERR_INVALID_ARG;
    l = &m->levels[level];
    i = vt_lower_bound(l, vaddress);
    if (i < l->count && l->items[i].vaddress == vaddress) {
        l->items[i].ptile = ptile;
    } else {
        if (l->count == l->capacity) {
            void* p = vt_grow(m->host, l->items, l->count, &l->capacity, sizeof(vt_entry));
            if (!p)
                return AGES_ERR_OUT_OF_MEMORY;
            l->items = (vt_entry*)p;
        }
        memmove(&l->items[i + 1u], &l->items[i], (size_t)(l->count - i) * sizeof(vt_entry));
        l->items[i].vaddress = vaddress;
        l->items[i].ptile = ptile;
        l->count++;
    }
    /* The page is mapped now. If the region cannot be queued, a full refresh has
     * been scheduled instead, so the caller must not undo anything. */
    (void)vt_push(m, vaddress, level, 0);
    return AGES_OK;
}

void ages_vt_epic_map_clear(ages_vt_epic_map* m, uint32_t vaddress, uint32_t level)
{
    vt_level* l;
    uint32_t i;
    if (level > m->max_level)
        return;
    l = &m->levels[level];
    i = vt_lower_bound(l, vaddress);
    if (i >= l->count || l->items[i].vaddress != vaddress)
        return;
    memmove(&l->items[i], &l->items[i + 1u], (size_t)(l->count - i - 1u) * sizeof(vt_entry));
    l->count--;
    (void)vt_push(m, vaddress, level, 0);
}

uint32_t ages_vt_epic_map_find(const ages_vt_epic_map* m, uint32_t vaddress, uint32_t level)
{
    const vt_level* l;
    uint32_t i;
    if (level > m->max_level)
        return AGES_VT_EPIC_NONE;
    l = &m->levels[level];
    i = vt_lower_bound(l, vaddress);
    return i < l->count && l->items[i].vaddress == vaddress ? l->items[i].ptile : AGES_VT_EPIC_NONE;
}

void ages_vt_epic_map_mark_all(ages_vt_epic_map* m)
{
    m->pending_count = 0;
    m->refresh = 0;
}

/* The record for the region itself: what its nearest mapped ancestor (or the
 * page) says, 0 (unmapped) when there is none. */
static ages_vt_table_write vt_cover(const ages_vt_epic_map* m, uint32_t vaddress, uint32_t level)
{
    ages_vt_table_write w;
    uint32_t l;
    w.vaddress = vaddress;
    w.ptile = 0;
    w.vlevel = 0;
    w.vlog_size = (uint8_t)level;
    for (l = level; l <= m->max_level; ++l) {
        uint32_t ptile = ages_vt_epic_map_find(m, vaddress & ~((1u << (2u * l)) - 1u), l);
        if (ptile != AGES_VT_EPIC_NONE) {
            w.ptile = (uint16_t)ptile;
            w.vlevel = (uint8_t)l;
            break;
        }
    }
    return w;
}

/* Mapped pages of level k inside the region (a, level), k < level. */
static void vt_range(const ages_vt_epic_map* m, uint32_t vaddress, uint32_t level, uint32_t k,
                     uint32_t* first, uint32_t* end)
{
    const vt_level* l = &m->levels[k];
    *first = vt_lower_bound(l, vaddress);
    *end = vt_lower_bound(l, vaddress + (1u << (2u * level)));
}

static void vt_cost(const ages_vt_epic_map* m, const vt_region* r, uint32_t per_mip[AGES_VT_MAX_LEVELS],
                    uint32_t* total)
{
    uint32_t mip, descendants = 0;
    memset(per_mip, 0, AGES_VT_MAX_LEVELS * sizeof(uint32_t));
    per_mip[r->level] = 1;
    *total = 1;
    if (r->top_only)
        return;
    for (mip = r->level; mip-- > 0;) {
        uint32_t first, end;
        vt_range(m, r->vaddress, r->level, mip, &first, &end);
        descendants += end - first;
        per_mip[mip] = 1u + descendants;
        *total += per_mip[mip];
    }
}

/* Painter's order: the region first, then mapped descendants from coarse to fine
 * (ExpandPageTableUpdatePainters). */
static void vt_emit(const ages_vt_epic_map* m, const vt_region* r, uint32_t mip, ages_vt_table_write* out,
                    uint32_t* at)
{
    uint32_t k;
    out[(*at)++] = vt_cover(m, r->vaddress, r->level);
    for (k = r->level; k-- > mip;) {
        uint32_t first, end, i;
        vt_range(m, r->vaddress, r->level, k, &first, &end);
        for (i = first; i < end; ++i) {
            ages_vt_table_write w;
            w.vaddress = m->levels[k].items[i].vaddress;
            w.ptile = (uint16_t)m->levels[k].items[i].ptile;
            w.vlevel = (uint8_t)k;
            w.vlog_size = (uint8_t)k;
            out[(*at)++] = w;
        }
    }
}

uint32_t ages_vt_epic_map_drain(ages_vt_epic_map* m, ages_vt_table_write* out, uint32_t capacity,
                                uint32_t mip_count[AGES_VT_MAX_LEVELS], int* more)
{
    uint32_t used = 0, taken = 0, written = 0, mip, i;
    memset(mip_count, 0, AGES_VT_MAX_LEVELS * sizeof(uint32_t));

    if (capacity == 0) {
        *more = m->pending_count != 0 || m->refresh != AGES_VT_EPIC_NONE;
        return 0;
    }

    /* Turn the next part of a full refresh into root-level regions. A root of a
     * rectangular texture reaches past the short side; the viewport clips it. */
    if (m->refresh != AGES_VT_EPIC_NONE) {
        uint32_t span = 1u << m->max_level;
        uint32_t roots_x = (m->width + span - 1u) >> m->max_level;
        uint32_t roots_y = (m->height + span - 1u) >> m->max_level;
        uint32_t total = roots_x * roots_y;
        uint32_t step = capacity / (m->max_level + 1u);
        if (step == 0)
            step = 1;
        while (step-- > 0 && m->refresh < total) {
            uint32_t x = m->refresh % roots_x, y = m->refresh / roots_x;
            if (vt_push(m, ages_vt_epic_morton(x << m->max_level, y << m->max_level), m->max_level, 0) != AGES_OK)
                break;
            m->refresh++;
        }
        if (m->refresh >= total)
            m->refresh = AGES_VT_EPIC_NONE;
    }

    /* How many whole regions fit; split the first one if it can never fit. */
    while (taken < m->pending_count) {
        vt_region r = m->pending[taken];
        uint32_t per_mip[AGES_VT_MAX_LEVELS], total;
        vt_cost(m, &r, per_mip, &total);
        if (total > capacity && r.level > 0 && !r.top_only) {
            uint32_t child, quarter = 1u << (2u * (r.level - 1u));
            m->pending[taken].top_only = 1;
            for (child = 0; child < 4; ++child) {
                if (vt_push(m, r.vaddress + child * quarter, r.level - 1u, 0) != AGES_OK) {
                    /* the push scheduled a full refresh and emptied the queue */
                    memset(mip_count, 0, AGES_VT_MAX_LEVELS * sizeof(uint32_t));
                    *more = 1;
                    return 0;
                }
            }
            continue;
        }
        if (total > capacity - used)
            break;
        used += total;
        for (mip = 0; mip < AGES_VT_MAX_LEVELS; ++mip)
            mip_count[mip] += per_mip[mip];
        ++taken;
    }

    for (mip = 0; mip <= m->max_level; ++mip) {
        for (i = 0; i < taken; ++i) {
            const vt_region* r = &m->pending[i];
            if (mip > r->level || (r->top_only && mip != r->level))
                continue;
            vt_emit(m, r, mip, out, &written);
        }
    }

    if (taken) {
        memmove(m->pending, &m->pending[taken], (size_t)(m->pending_count - taken) * sizeof(vt_region));
        m->pending_count -= taken;
    }
    *more = m->pending_count != 0 || m->refresh != AGES_VT_EPIC_NONE;
    return written;
}
