// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Plugin descriptor of the "ability" system.
#include "iface_abilities.hpp"
#include "iface_net.hpp"
#include "runtime.hpp"
#include <string.h>

using namespace ages;
using namespace ages::ab;

namespace {

ages_ability_api g_api;

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(ages_host_api) || !host->mem_alloc || !host->mem_free || !host->log)
        return AGES_ERR_INVALID_ARG;
    ages_plugin_ctx* ctx = Host(host).create<ages_plugin_ctx>(Host(host));
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    *out = ctx;
    return AGES_OK;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    Context& c = ctx->c;
    for (World* w : c.worlds) {
        if (!w) continue;
        world_destroy_all(*w);
        c.host.destroy(w);
    }
    c.worlds.clear();
    assets_destroy(c);
    Host host = c.host;
    host.destroy(ctx);
}

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    return ctx ? state_save_all(ctx->c, out) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    return ctx ? state_load_all(ctx->c, blob, size) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL query_key(ages_plugin_ctx*, const char* key, int64_t* out)
{
    if (!key || !out) return AGES_ERR_INVALID_ARG;
    struct Entry {
        const char* key;
        int64_t value;
    };
    static const Entry entries[] = {{"max_worlds", 1024},
                                    {"max_actors", 1 << 24},
                                    {"max_period_catchup", 8},
                                    {"calc_max_instructions", AGES_AB_CALC_MAX_CODE},
                                    {"calc_max_stack", AGES_AB_CALC_MAX_STACK},
                                    {"event_size", sizeof(ages_ab_event)},
                                    {"net", 0},
                                    {"deterministic", 1}};
    for (const Entry& e : entries)
        if (strcmp(e.key, key) == 0) {
            *out = e.value;
            return AGES_OK;
        }
    return AGES_ERR_NOT_FOUND;
}

// AGES_AB_TEST_STATE_SCHEMA builds the test-only ages_ability_schema2 image
// (tests/swap_refusal.cpp): it writes schema 2 and claims to read 1, but its
// state_load reads only 2, like a format change that forgot its migration.
#ifdef AGES_AB_TEST_STATE_SCHEMA
#define AB_DESC_SCHEMA AGES_AB_TEST_STATE_SCHEMA
#else
#define AB_DESC_SCHEMA AGES_ABILITY_STATE_SCHEMA
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "ability", "ages-ability " __DATE__, AGES_ABILITY_API_MAJOR, AGES_ABILITY_API_MINOR,
    AB_DESC_SCHEMA, AGES_ABILITY_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC | AGES_CAP_DEBUG_SNAPSHOT,
    init, shutdown, state_save, state_load, query_key, &g_api,
};

}  // namespace

AGES_PLUGIN_ENTRY(ability)
{
    if (host_abi_major != AGES_ABI_MAJOR) return nullptr;
    g_api.size = sizeof g_api;
    g_api.version = AGES_ABILITY_API_MINOR;
    api_fill_core(g_api);
    abl_api_fill(g_api);
    net_api_fill(g_api);
    return &kDesc;
}
