/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * Test fixture: a plugin that passes preflight and init, accepts every asset
 * registration, and then fails state_load, so the loader must roll the swap back.
 * Build with -DFAIL_NAME="sobj" (or "hsm"), and the API major and state schema of
 * that system in FAIL_API_MAJOR and FAIL_SCHEMA: preflight must pass. The folder
 * name ends in ~ so Unity does not import it. */
#include "ages/ages_plugin.h"

#ifndef FAIL_NAME
#define FAIL_NAME "sobj"
#endif

#ifndef FAIL_API_MAJOR
#define FAIL_API_MAJOR 1
#endif
#ifndef FAIL_SCHEMA
#define FAIL_SCHEMA 1
#endif

typedef struct { uint32_t size, version; void* fn[32]; } stub_table;
static stub_table table;
static const ages_host_api* host_api;

static ages_result AGES_CALL stub(void) { return AGES_OK; }

static ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    host_api = host;
    table.size = sizeof table;
    for (int i = 0; i < 32; i++) table.fn[i] = (void*)stub;
    *out = (ages_plugin_ctx*)host->mem_alloc(host->user, 64, 8, AGES_MEM_GENERAL);
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}
static void AGES_CALL shutdown_ctx(ages_plugin_ctx* ctx) { host_api->mem_free(host_api->user, ctx); }
static ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    (void)ctx; (void)out;
    return AGES_OK;
}
static ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    (void)ctx; (void)blob; (void)size;
    return AGES_ERR_CORRUPT_DATA;
}
static ages_result AGES_CALL query(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    (void)ctx; (void)key; (void)out;
    return AGES_ERR_NOT_FOUND;
}

static const ages_plugin_desc desc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    FAIL_NAME, "fails-state-load", FAIL_API_MAJOR, 0, FAIL_SCHEMA, 1, AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS,
    init, shutdown_ctx, state_save, state_load, query, &table,
};

AGES_PLUGIN_ENTRY(fail) { return host_abi_major == AGES_ABI_MAJOR ? &desc : 0; }
