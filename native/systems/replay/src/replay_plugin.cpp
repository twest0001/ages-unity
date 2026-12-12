// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// replay_plugin.cpp - descriptor, context, function table, query (AGES own code, MIT).
// Spec: docs/systems/replay/DESIGN.md 8.
#include "replay_recorder.hpp"

#include <new>

namespace ages {
namespace replay {
namespace {

ages_replay_api g_api; // filled by ages_plugin_get; zero-initialised

ages_result AGES_CALL inspect(ages_plugin_ctx* ctx, const void* data, uint64_t size, ages_replay_info* out) {
    if (!ctx || !data || !out) return AGES_ERR_INVALID_ARG;
    return inspect_file(reinterpret_cast<Ctx*>(ctx)->host, data, size, out);
}

ages_result AGES_CALL recover(ages_plugin_ctx* ctx, const void* data, uint64_t size, const ages_writer* out) {
    if (!ctx || !data || !out || !out->write) return AGES_ERR_INVALID_ARG;
    return recover_file(reinterpret_cast<Ctx*>(ctx)->host, data, size, out);
}

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out_ctx) {
    if (!out_ctx) return AGES_ERR_INVALID_ARG;
    *out_ctx = nullptr;
    if (!host || host->size < sizeof *host || host->version != AGES_HOST_API_VERSION || !host->mem_alloc ||
        !host->mem_free || !host->log || !host->worker_count || !host->time_ns || !host->space)
        return AGES_ERR_INVALID_ARG;
    void* mem = mem_alloc(host, sizeof(Ctx), AGES_MEM_GENERAL);
    if (!mem) return AGES_ERR_OUT_OF_MEMORY;
    Ctx* ctx = new (mem) Ctx();
    ctx->host = host;
    HandlePool* pools[] = { &ctx->recorders, &ctx->players };
    for (HandlePool* p : pools) p->generation.b.host = p->free_list.b.host = p->items.b.host = host;
    *out_ctx = reinterpret_cast<ages_plugin_ctx*>(ctx);
    return AGES_OK;
}

void AGES_CALL shutdown(ages_plugin_ctx* pctx) {
    if (!pctx) return;
    Ctx* ctx = reinterpret_cast<Ctx*>(pctx);
    destroy_all_players(ctx);
    destroy_recorders(ctx);
    HandlePool* pools[] = { &ctx->recorders, &ctx->players };
    for (HandlePool* p : pools) {
        p->generation.release();
        p->free_list.release();
        p->items.release();
    }
    const ages_host_api* host = ctx->host;
    ctx->~Ctx();
    mem_free(host, ctx);
}

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out) {
    return replay_state_save(reinterpret_cast<Ctx*>(ctx), out);
}
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size) {
    return replay_state_load(reinterpret_cast<Ctx*>(ctx), blob, size);
}

ages_result AGES_CALL query(ages_plugin_ctx* ctx, const char* key, int64_t* out) {
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    const struct { const char* key; int64_t value; } keys[] = {
        { "max_recorders", AGES_REPLAY_MAX_RECORDERS },
        { "max_players", AGES_REPLAY_MAX_PLAYERS },
        { "format_version", AGES_REPLAY_FORMAT_VERSION },
        { "codec_version", AGES_REPLAY_CODEC_VERSION },
        { "max_channels", AGES_REPLAY_MAX_CHANNELS },
        { "max_var_bytes", AGES_REPLAY_MAX_VAR_BYTES },
        { "keyframe_slices", 0 }, // keyframes are written inside commit_frame
    };
    for (const auto& k : keys) {
        if (strcmp(k.key, key) == 0) {
            *out = k.value;
            return AGES_OK;
        }
    }
    return AGES_ERR_NOT_FOUND;
}

const ages_plugin_desc g_desc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION,
    AGES_ABI_MAJOR, AGES_ABI_MINOR,
    AGES_REPLAY_SYSTEM_NAME, "ages_replay " __DATE__,
    AGES_REPLAY_API_MAJOR, AGES_REPLAY_API_MINOR,
    AGES_REPLAY_STATE_SCHEMA, AGES_REPLAY_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC,
    init, shutdown, state_save, state_load, query, &g_api,
};

} // namespace

void destroy_recorders(Ctx* ctx) {
    for (uint32_t i = 0; i < ctx->recorders.items.count(); ++i) {
        Recorder* r = static_cast<Recorder*>(ctx->recorders.items[i]);
        if (!r) continue;
        ctx->recorders.items[i] = nullptr;
        recorder_delete(r);
    }
}

} // namespace replay
} // namespace ages

AGES_PLUGIN_ENTRY(replay) {
    if (host_abi_major != AGES_ABI_MAJOR) return nullptr;
    ages_replay_api& api = ages::replay::g_api;
    api.size = sizeof api;
    api.version = AGES_REPLAY_API_MINOR;
    ages::replay::fill_recorder_api(&api);
    ages::replay::fill_player_api(&api);
    api.inspect = ages::replay::inspect;
    api.recover = ages::replay::recover;
    return &ages::replay::g_desc;
}
