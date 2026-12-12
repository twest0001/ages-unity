/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * Test fixture: a system "partest" whose query("probe") fans out through
 * host->parallel_for the way a MAIN call does. It returns the number of distinct
 * worker indices that ran, or AGES_ERR_INTERNAL if an item was missed or run
 * twice, a worker index was out of range, or the nested call left the thread
 * that made it. query("flags") returns host->flags. The folder name ends in ~ so
 * Unity does not import it. */
#include <string.h>

#include "ages/ages_plugin.h"

#define ITEMS 2000u
#define MAX_WORKERS 1024u

typedef struct { uint32_t size, version; } api_table;
static const api_table table = { sizeof(api_table), 0 };

typedef struct {
    const ages_host_api* host;
    uint32_t workers, bad, nested;
    uint8_t hits[ITEMS];
    uint8_t used[MAX_WORKERS];
} fan;

static __thread int t_calling_nested;

static void AGES_CALL nested_range(void* user, uint32_t begin, uint32_t end, uint32_t worker)
{
    fan* f = (fan*)user;
    (void)worker;
    if (!t_calling_nested) __atomic_store_n(&f->bad, 1u, __ATOMIC_RELAXED);
    __atomic_add_fetch(&f->nested, end - begin, __ATOMIC_RELAXED);
}

static void AGES_CALL range(void* user, uint32_t begin, uint32_t end, uint32_t worker)
{
    fan* f = (fan*)user;
    if (worker >= f->workers || worker >= MAX_WORKERS || end > ITEMS) {
        __atomic_store_n(&f->bad, 1u, __ATOMIC_RELAXED);
        return;
    }
    __atomic_store_n(&f->used[worker], 1, __ATOMIC_RELAXED);
    for (uint32_t i = begin; i < end; ++i) {
        for (volatile uint32_t spin = 0; spin < 20000u; ++spin) {} /* so that other workers join in */
        __atomic_add_fetch(&f->hits[i], 1, __ATOMIC_RELAXED);
    }
    if (begin == 0) {
        t_calling_nested = 1;
        f->host->parallel_for(f->host->user, 64, 4, nested_range, f);
        t_calling_nested = 0;
    }
}

static const ages_host_api* host_api;

static ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    host_api = host;
    *out = (ages_plugin_ctx*)host->mem_alloc(host->user, 16, 8, AGES_MEM_GENERAL);
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}
static void AGES_CALL shutdown_ctx(ages_plugin_ctx* ctx) { host_api->mem_free(host_api->user, ctx); }

static ages_result AGES_CALL query(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    (void)ctx;
    if (strcmp(key, "flags") == 0) {
        *out = host_api->flags;
        return AGES_OK;
    }
    if (strcmp(key, "probe") != 0) return AGES_ERR_NOT_FOUND;
    fan* f = (fan*)host_api->mem_alloc(host_api->user, sizeof(fan), 16, AGES_MEM_TEMP);
    if (!f) return AGES_ERR_OUT_OF_MEMORY;
    memset(f, 0, sizeof *f);
    f->host = host_api;
    f->workers = host_api->worker_count(host_api->user);
    host_api->parallel_for(host_api->user, ITEMS, 8, range, f);
    int ok = !f->bad && f->nested == 64;
    for (uint32_t i = 0; i < ITEMS; ++i) ok &= f->hits[i] == 1;
    int64_t used = 0;
    for (uint32_t i = 0; i < MAX_WORKERS; ++i) used += f->used[i];
    host_api->mem_free(host_api->user, f);
    *out = used;
    return ok ? AGES_OK : AGES_ERR_INTERNAL;
}

static const ages_plugin_desc desc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "partest", "parallel_for probe", 1, 0, 1, 1, AGES_CAP_HOST_PARALLEL,
    init, shutdown_ctx, 0, 0, query, &table,
};

AGES_PLUGIN_ENTRY(partest) { return host_abi_major == AGES_ABI_MAJOR ? &desc : 0; }
