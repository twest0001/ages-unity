// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "move" library's descriptor and function table.
#include <string.h>

#include "src/net_api.hpp"
#include "src/runtime.hpp"

namespace {

using ages::Host;
namespace move = ages::move;

const ages_move_api kApi = {
    sizeof(ages_move_api),
    AGES_MOVE_API_MINOR,
    move::settings_default,
    move::set_cook,
    move::asset_register,
    move::asset_unregister,
    move::world_create,
    move::world_destroy,
    move::tags_define,
    move::world_set_query_provider,
    move::world_stats,
    move::character_create,
    move::character_destroy,
    move::character_set_capsule,
    move::character_set_state,
    move::characters_list,
    move::inputs_write,
    move::commands_queue,
    move::bodies_write,
    move::tick_begin,
    move::step_range,
    move::resolve_range,
    move::tick_end,
    move::sync_states,
    move::history_read,
    move::body_pose_at,
    move::present_range,
    move::character_tags,
    move::net::pack_inputs,
    move::net::pack_state,
    move::net::receive,
    move::net::resim_begin,
};

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host) || !host->space) return AGES_ERR_INVALID_ARG;
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    move::clear_all(ctx);
    move::sets_clear(ctx);
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    static const struct {
        const char* key;
        int64_t value;
    } kLimits[] = {
        { "max_worlds", AGES_MOVE_MAX_WORLDS },
        { "max_characters", AGES_MOVE_MAX_CHARACTERS },
        { "max_modes", AGES_MOVE_MAX_MODES },
        { "max_curves", AGES_MOVE_MAX_CURVES },
        { "max_curve_samples", AGES_MOVE_MAX_CURVE_SAMPLES },
        { "max_queries_per_round", AGES_MOVE_MAX_QUERIES_PER_ROUND },
        { "max_queries_per_tick", AGES_MOVE_MAX_QUERIES_PER_TICK },
        { "max_query_rounds", AGES_MOVE_MAX_QUERY_ROUNDS },
        { "max_hits", AGES_MOVE_MAX_HITS },
        { "max_layered_moves", AGES_MOVE_MAX_LAYERED_MOVES },
        { "max_modifiers", AGES_MOVE_MAX_MODIFIERS },
        { "max_commands_per_tick", AGES_MOVE_MAX_COMMANDS_PER_TICK },
        { "max_events_per_tick", AGES_MOVE_MAX_EVENTS_PER_TICK },
        { "max_history", AGES_MOVE_MAX_HISTORY },
        { "max_bodies", AGES_MOVE_MAX_BODIES },
    };
    for (const auto& l : kLimits) {
        if (strcmp(l.key, key) == 0) {
            *out = l.value;
            return AGES_OK;
        }
    }
    return AGES_ERR_NOT_FOUND;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

// AGES_MOVE_TEST_STATE_SCHEMA builds the test-only ages_move_schema2 image
// (tests/swap_refusal.cpp): it writes schema 2 and claims to read 1, but its
// state_load reads only 2, like a format change that forgot its migration.
#ifdef AGES_MOVE_TEST_STATE_SCHEMA
#define MOVE_DESC_SCHEMA AGES_MOVE_TEST_STATE_SCHEMA
#else
#define MOVE_DESC_SCHEMA AGES_MOVE_STATE_SCHEMA
#endif

// AGES_CAP_DETERMINISTIC comes after the Linux/Windows blob comparison.
const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc),
    AGES_PLUGIN_DESC_VERSION,
    AGES_ABI_MAJOR,
    AGES_ABI_MINOR,
    "move",
    AGES_BUILD_ID,
    AGES_MOVE_API_MAJOR,
    AGES_MOVE_API_MINOR,
    MOVE_DESC_SCHEMA,
    AGES_MOVE_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS,
    init,
    shutdown,
    move::state_save,
    move::state_load,
    query_key,
    &kApi,
};

}  // namespace

AGES_PLUGIN_ENTRY(move) { return host_abi_major == AGES_ABI_MAJOR ? &kDesc : nullptr; }
