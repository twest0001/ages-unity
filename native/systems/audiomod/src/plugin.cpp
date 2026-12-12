// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ages_plugin_get, the descriptor, the API table and the state blob of the
// audiomod system.
#include <string.h>

#include "src/world.hpp"

namespace ages {
namespace am {
namespace {

void AGES_CALL am_shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    analysis_shutdown(ctx);
    tables_shutdown(ctx);
    motors_shutdown(ctx);
    mixing_shutdown(ctx);
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL am_init(const ages_host_api* api, ages_plugin_ctx** out_ctx)
{
    if (!api || !out_ctx || api->version < AGES_HOST_API_VERSION || api->size < sizeof(ages_host_api) ||
        !api->mem_alloc || !api->mem_free || !api->space)
        return AGES_ERR_INVALID_ARG;
    *out_ctx = nullptr;
    const Host host(api);
    ages_plugin_ctx* ctx = host.create<ages_plugin_ctx>();
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    ctx->host = host;
    ages_result r = mixing_init(ctx);
    if (r >= 0) r = motors_init(ctx);
    if (r >= 0) r = tables_init(ctx);
    if (r >= 0) r = analysis_init(ctx);
    if (r < 0) {
        am_shutdown(ctx);
        return r;
    }
    *out_ctx = ctx;
    return AGES_OK;
}

// Banks and tables are host assets: the host registers them again before load.
ages_result AGES_CALL am_state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    BlobWriter writer(ctx->host, kSystemName, AGES_AM_STATE_SCHEMA);
    ages_result r = mixing_save(ctx, writer);
    if (r >= 0) r = motors_save(ctx, writer);
    if (r >= 0) r = analysis_save(ctx, writer);
    return r < 0 ? r : writer.finish(out);
}

// Motors and analyzers go back to empty.
ages_result reset_for_load(ages_plugin_ctx* ctx)
{
    motors_shutdown(ctx);
    analysis_shutdown(ctx);
    const ages_result r = motors_init(ctx);
    return r < 0 ? r : analysis_init(ctx);
}

ages_result AGES_CALL am_state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->worlds->pool.size()) return AGES_ERR_STATE;
    BlobReader reader;
    ages_result r = reader.open(blob, blob_size, kSystemName);
    if (r < 0) return r;
    if (reader.schema() != AGES_AM_STATE_SCHEMA) return AGES_ERR_VERSION;
    r = reset_for_load(ctx);

    bool seen_worlds = false, seen_motors = false, seen_analyzers = false;
    ages_state_chunk chunk;
    while (r >= 0 && reader.next_chunk(&chunk)) {
        bool* seen = chunk.tag == kChunkWorlds      ? &seen_worlds
                     : chunk.tag == kChunkMotors    ? &seen_motors
                     : chunk.tag == kChunkAnalyzers ? &seen_analyzers
                                                    : nullptr;
        if (!seen) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) r = AGES_ERR_VERSION;
            continue;
        }
        if (*seen) {
            r = AGES_ERR_CORRUPT_DATA;
        } else {
            *seen = true;
            if (chunk.tag == kChunkWorlds)
                r = mixing_load_chunk(ctx, reader, chunk);
            else if (chunk.tag == kChunkMotors)
                r = motors_load_chunk(ctx, reader, chunk);
            else
                r = analysis_load_chunk(ctx, reader, chunk);
        }
    }
    if (r >= 0 && !seen_worlds) r = AGES_ERR_CORRUPT_DATA;
    if (r < 0) {
        worlds_clear(ctx);
        reset_for_load(ctx);
    }
    return r;
}

ages_result AGES_CALL am_query(ages_plugin_ctx* ctx, const char* key, int64_t* out_value)
{
    if (!ctx || !key || !out_value) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_banks")) *out_value = AGES_AM_MAX_BANKS;
    else if (!strcmp(key, "max_worlds")) *out_value = AGES_AM_MAX_WORLDS;
    else if (!strcmp(key, "max_motors")) *out_value = AGES_AM_MAX_MOTORS;
    else if (!strcmp(key, "max_tables")) *out_value = AGES_AM_MAX_TABLES;
    else if (!strcmp(key, "max_analyzers")) *out_value = AGES_AM_MAX_ANALYZERS;
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

const ages_am_api g_api = {
    sizeof(ages_am_api),
    AGES_AM_API_MINOR,
    api::bank_register,
    api::bank_unregister,
    api::world_create,
    api::world_destroy,
    api::world_update,
    api::mix_activate,
    api::mix_deactivate,
    api::mix_set_stages,
    api::bus_set_value,
    api::bus_clear_value,
    api::generator_retrigger,
    api::follower_bind,
    api::values_read,
    api::zone_set,
    api::zone_remove,
    api::listener_update,
    api::zones_sources,
    api::palette_start,
    api::palette_stop,
    api::points_set,
    api::ambience_update,
    api::voice_ended,
    api::voice_moved,
    api::motor_create,
    api::motor_destroy,
    api::motor_reset,
    api::motors_update,
    api::table_register,
    api::table_unregister,
    api::table_render,
    api::analyzer_create,
    api::analyzer_destroy,
    api::analyzer_push,
    api::analyzer_read,
    api::analyze_offline,
};

const ages_plugin_desc g_desc = {
    sizeof(ages_plugin_desc),
    AGES_PLUGIN_DESC_VERSION,
    AGES_ABI_MAJOR,
    AGES_ABI_MINOR,
    kSystemName,
    "audiomod 1.0",
    AGES_AM_API_MAJOR,
    AGES_AM_API_MINOR,
    AGES_AM_STATE_SCHEMA,
    AGES_AM_STATE_SCHEMA,
    AGES_CAP_BATCH_JOBS | AGES_CAP_STATE_SAVE,
    am_init,
    am_shutdown,
    am_state_save,
    am_state_load,
    am_query,
    &g_api,
};

}  // namespace
}  // namespace am
}  // namespace ages

AGES_PLUGIN_ENTRY(audiomod) { return host_abi_major == AGES_ABI_MAJOR ? &ages::am::g_desc : 0; }
