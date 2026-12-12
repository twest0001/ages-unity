// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "cine" plugin: descriptor, function table, lifetime and the editor curve
// helpers.
#include "cine_internal.hpp"

namespace ages {
namespace cine {
namespace {

ages_result AGES_CALL curve_evaluate(ages_plugin_ctx* ctx, const ages_cine_channel_desc* channel,
                                     const ages_cine_key* keys, ages_cine_rate tick_rate,
                                     const ages_cine_time* times, double* out_values, uint32_t count)
{
    if (!ctx || !channel || (count && (!times || !out_values)) || (channel->key_count && !keys))
        return AGES_ERR_INVALID_ARG;
    if (tick_rate.num <= 0 || tick_rate.den <= 0) return AGES_ERR_INVALID_ARG;
    if (channel->kind != AGES_CINE_CHANNEL_CURVE && channel->kind != AGES_CINE_CHANNEL_STEPPED)
        return AGES_ERR_INVALID_ARG;
    if (channel->pre_extrap < 0 || channel->pre_extrap > AGES_CINE_EXTRAP_NONE || channel->post_extrap < 0 ||
        channel->post_extrap > AGES_CINE_EXTRAP_NONE)
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 1; i < channel->key_count; ++i)
        if (keys[channel->first_key + i].tick <= keys[channel->first_key + i - 1].tick) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        const double t = double(times[i].tick) + times[i].subframe;
        if (!finite_d(t)) return AGES_ERR_INVALID_ARG;
        double value = 0.0;
        const int32_t has = channel->kind == AGES_CINE_CHANNEL_STEPPED
                                ? ages_cine_epic_stepped_eval(channel, keys, t, &value)
                                : ages_cine_epic_curve_eval(channel, keys, tick_rate, t, &value);
        out_values[i] = has ? value : channel->default_value;
    }
    return AGES_OK;
}

ages_result AGES_CALL curve_auto_tangents(ages_plugin_ctx* ctx, ages_cine_key* keys, uint32_t count,
                                          ages_cine_rate tick_rate)
{
    if (!ctx || (count && !keys) || tick_rate.num <= 0 || tick_rate.den <= 0) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 1; i < count; ++i)
        if (keys[i].tick <= keys[i - 1].tick) return AGES_ERR_INVALID_ARG;
    if (count) ages_cine_epic_auto_tangents(keys, count, tick_rate);
    return AGES_OK;
}

const ages_cine_api kApi = {
    sizeof(ages_cine_api), AGES_CINE_API_MINOR,
    sequence_cook, asset_register, asset_unregister, asset_info, asset_slots, asset_bindings,
    player_create, player_destroy, player_play, player_pause, player_stop, player_set_time,
    player_set_initial, player_get_initial,
    advance, evaluate,
    player_info, player_sections,
    curve_evaluate, curve_auto_tangents,
};

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host)) return AGES_ERR_INVALID_ARG;
    ages_plugin_ctx* ctx = Host(host).create<ages_plugin_ctx>(Host(host));
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    ctx->players.init(ctx->host, AGES_CINE_MAX_PLAYERS);
    *out = ctx;
    return AGES_OK;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    for (uint32_t i = 0; i < ctx->player_data.size(); ++i) destroy_player(ctx, i);
    for (Asset* asset : ctx->assets) destroy_asset(ctx, asset);
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_assets")) *out = AGES_CINE_MAX_ASSETS;
    else if (!strcmp(key, "max_players")) *out = AGES_CINE_MAX_PLAYERS;
    else if (!strcmp(key, "max_slots")) *out = AGES_CINE_MAX_SLOTS;
    else if (!strcmp(key, "max_depth")) *out = AGES_CINE_MAX_DEPTH;
    else if (!strcmp(key, "max_samples")) *out = AGES_CINE_MAX_SAMPLES;
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "cine", AGES_BUILD_ID, AGES_CINE_API_MAJOR, AGES_CINE_API_MINOR,
    AGES_CINE_STATE_SCHEMA, AGES_CINE_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace
}  // namespace cine
}  // namespace ages

AGES_PLUGIN_ENTRY(cine) { return host_abi_major == AGES_ABI_MAJOR ? &ages::cine::kDesc : nullptr; }
