// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ages_plugin_get, the descriptor and the API table of the music system.
#include <string.h>

#include "src/context.hpp"
#include "src/synth.h"

namespace ages {
namespace mus {
namespace {

void AGES_CALL mus_shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    players_destroy_all(*ctx);  // releases every hold on the assets below
    ctx->songs.shutdown();
    ctx->patterns.shutdown();
    bank_destroy(ctx->bank);
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL mus_init(const ages_host_api* api, ages_plugin_ctx** out_ctx)
{
    if (!api || !out_ctx || api->version < AGES_HOST_API_VERSION || api->size < sizeof(ages_host_api) ||
        !api->mem_alloc || !api->mem_free)
        return AGES_ERR_INVALID_ARG;
    *out_ctx = nullptr;
    const Host host(api);
    ages_plugin_ctx* ctx = host.create<ages_plugin_ctx>(host);
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    ctx->songs.init(host);
    ctx->patterns.init(host);
    ctx->bank = bank_create(api);
    if (!ctx->bank) {
        mus_shutdown(ctx);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    *out_ctx = ctx;
    return AGES_OK;
}

ages_result AGES_CALL mus_query(ages_plugin_ctx* ctx, const char* key, int64_t* out_value)
{
    if (!ctx || !key || !out_value) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_songs")) *out_value = AGES_MUS_MAX_SONGS;
    else if (!strcmp(key, "max_players")) *out_value = AGES_MUS_MAX_PLAYERS;
    else if (!strcmp(key, "max_voices")) *out_value = AGES_MUS_MAX_VOICES;
    else if (!strcmp(key, "block_frames")) *out_value = AGES_MUS_BLOCK_FRAMES;
    else if (!strcmp(key, "ticks_per_quarter")) *out_value = AGES_MUS_TICKS_PER_QUARTER;
    else if (!strcmp(key, "max_samples")) *out_value = AGES_MUS_MAX_SAMPLES;
    else if (!strcmp(key, "max_instruments")) *out_value = AGES_MUS_MAX_INSTRUMENTS;
    else if (!strcmp(key, "max_patterns")) *out_value = AGES_MUS_MAX_PATTERNS;
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

ages_result AGES_CALL mus_state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    return ctx && out && out->write ? state_save(*ctx, out) : AGES_ERR_INVALID_ARG;
}
ages_result AGES_CALL mus_state_load(ages_plugin_ctx* ctx, const void* data, uint64_t size)
{
    return ctx && data ? state_load(*ctx, data, size) : AGES_ERR_INVALID_ARG;
}

// ---- songs ------------------------------------------------------------------

ages_result AGES_CALL mus_song_register(ages_plugin_ctx* ctx, uint64_t id, const ages_mus_song_desc* desc)
{
    if (!ctx || !desc || desc->size < sizeof *desc || desc->version < AGES_MUS_SONG_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    return ctx->songs.add(id, *desc);
}

ages_result AGES_CALL mus_song_unregister(ages_plugin_ctx* ctx, uint64_t id)
{
    return ctx ? ctx->songs.remove(id) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL mus_song_info(ages_plugin_ctx* ctx, uint64_t id, ages_mus_song_info* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const Song* song = ctx->songs.find(id);
    return song ? song_info(*song, out) : AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL mus_song_tracks(ages_plugin_ctx* ctx, uint64_t id, uint32_t first, uint32_t count,
                                      ages_mus_track_info* out, uint32_t* out_total)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const Song* song = ctx->songs.find(id);
    return song ? song_tracks(*song, first, count, out, out_total) : AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL mus_song_markers(ages_plugin_ctx* ctx, uint64_t id, int32_t kind, uint32_t first,
                                       uint32_t count, ages_mus_marker* out, uint32_t* out_total)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const Song* song = ctx->songs.find(id);
    return song ? song_markers(*song, kind, first, count, out, out_total) : AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL mus_song_convert(ages_plugin_ctx* ctx, uint64_t id, const ages_mus_position* positions,
                                       uint32_t count, ages_mus_time* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const Song* song = ctx->songs.find(id);
    return song ? song_convert(*song, positions, count, out) : AGES_ERR_NOT_FOUND;
}

// ---- assets -----------------------------------------------------------------

ages_result AGES_CALL mus_sample_register(ages_plugin_ctx* ctx, uint64_t id, const ages_mus_sample_desc* desc)
{
    return ctx ? bank_sample_register(ctx->bank, id, desc) : AGES_ERR_INVALID_ARG;
}
ages_result AGES_CALL mus_sample_unregister(ages_plugin_ctx* ctx, uint64_t id)
{
    return ctx ? bank_sample_unregister(ctx->bank, id) : AGES_ERR_INVALID_ARG;
}
ages_result AGES_CALL mus_instrument_register(ages_plugin_ctx* ctx, uint64_t id,
                                              const ages_mus_instrument_desc* desc)
{
    return ctx ? bank_instrument_register(ctx->bank, id, desc) : AGES_ERR_INVALID_ARG;
}
ages_result AGES_CALL mus_instrument_unregister(ages_plugin_ctx* ctx, uint64_t id)
{
    return ctx ? bank_instrument_unregister(ctx->bank, id) : AGES_ERR_INVALID_ARG;
}
ages_result AGES_CALL mus_pattern_register(ages_plugin_ctx* ctx, uint64_t id, const ages_mus_pattern_desc* desc)
{
    if (!ctx || !desc || desc->size < sizeof *desc || desc->version < AGES_MUS_PATTERN_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    return ctx->patterns.add(id, *desc);
}
ages_result AGES_CALL mus_pattern_unregister(ages_plugin_ctx* ctx, uint64_t id)
{
    return ctx ? ctx->patterns.remove(id) : AGES_ERR_INVALID_ARG;
}

// ---- players ----------------------------------------------------------------

ages_result AGES_CALL mus_player_create(ages_plugin_ctx* ctx, const ages_mus_player_desc* desc,
                                        ages_mus_player* out)
{
    if (!ctx || !desc || !out || desc->size < sizeof *desc || desc->version < AGES_MUS_PLAYER_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    return player_create(*ctx, *desc, out);
}
ages_result AGES_CALL mus_player_destroy(ages_plugin_ctx* ctx, ages_mus_player player)
{
    return ctx ? player_destroy(*ctx, player) : AGES_ERR_INVALID_ARG;
}
ages_result AGES_CALL mus_player_post(ages_plugin_ctx* ctx, const ages_mus_command* commands, uint32_t count)
{
    return ctx ? player_post(*ctx, commands, count) : AGES_ERR_INVALID_ARG;
}
ages_result AGES_CALL mus_player_state(ages_plugin_ctx* ctx, const ages_mus_player* players, uint32_t count,
                                       ages_mus_player_state* out)
{
    return ctx ? player_snapshot(*ctx, players, count, out) : AGES_ERR_INVALID_ARG;
}
ages_result AGES_CALL mus_player_lookahead(ages_plugin_ctx* ctx, ages_mus_player player, uint32_t frames,
                                           uint32_t kind_mask, ages_mus_event* out, uint32_t capacity,
                                           uint32_t* out_count, uint64_t* out_base)
{
    return ctx ? player_lookahead(*ctx, player, frames, kind_mask, out, capacity, out_count, out_base)
               : AGES_ERR_INVALID_ARG;
}
ages_result AGES_CALL mus_render_range(ages_plugin_ctx* ctx, const ages_mus_render_packet* packet, uint32_t begin,
                                       uint32_t end)
{
    if (!ctx || !packet || packet->size < sizeof *packet || packet->version < AGES_MUS_RENDER_PACKET_VERSION)
        return AGES_ERR_INVALID_ARG;
    return render_range(*ctx, *packet, begin, end);
}

const ages_mus_api g_api = {
    sizeof(ages_mus_api),
    AGES_MUS_API_MINOR,
    mus_song_register,
    mus_song_unregister,
    mus_song_info,
    mus_song_tracks,
    mus_song_markers,
    mus_song_convert,
    mus_sample_register,
    mus_sample_unregister,
    mus_instrument_register,
    mus_instrument_unregister,
    mus_pattern_register,
    mus_pattern_unregister,
    mus_player_create,
    mus_player_destroy,
    mus_player_post,
    mus_player_state,
    mus_player_lookahead,
    mus_render_range,
};

const ages_plugin_desc g_desc = {
    sizeof(ages_plugin_desc),
    AGES_PLUGIN_DESC_VERSION,
    AGES_ABI_MAJOR,
    AGES_ABI_MINOR,
    "music",
    "music 1.0",
    AGES_MUS_API_MAJOR,
    AGES_MUS_API_MINOR,
    AGES_MUS_STATE_SCHEMA,
    AGES_MUS_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_DETERMINISTIC | AGES_CAP_BATCH_JOBS,
    mus_init,
    mus_shutdown,
    mus_state_save,
    mus_state_load,
    mus_query,
    &g_api,
};

}  // namespace
}  // namespace mus
}  // namespace ages

AGES_PLUGIN_ENTRY(music) { return host_abi_major == AGES_ABI_MAJOR ? &ages::mus::g_desc : 0; }
