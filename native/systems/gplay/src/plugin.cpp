// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "gplay" library: descriptor, function table and context lifetime.
#include <string.h>

#include "src/iface_interact.hpp"
#include "src/iface_target.hpp"
#include "src/module.hpp"

namespace {

using ages::Host;
namespace gp = ages::gplay;

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host)) return AGES_ERR_INVALID_ARG;
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    gp::clear_worlds(*ctx);
    for (uint32_t i = 0; i < ctx->assets.size(); ++i) {
        ctx->host.free(ctx->assets[i]->words);
        ctx->host.destroy(ctx->assets[i]);
    }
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
        { "max_worlds", AGES_GPLAY_MAX_WORLDS },
        { "max_context_slots", AGES_GPLAY_MAX_CONTEXT_SLOTS },
        { "max_conditions", AGES_GPLAY_MAX_CONDITIONS },
        { "max_value_tags", AGES_GPLAY_MAX_VALUE_TAGS },
        { "max_target_tasks", AGES_GPLAY_MAX_TARGET_TASKS },
        { "max_targets", AGES_GPLAY_MAX_TARGETS },
        { "max_ignored", AGES_GPLAY_MAX_IGNORED },
        { "max_session_slots", AGES_GPLAY_MAX_SESSION_SLOTS },
        { "max_bind_blocks", AGES_GPLAY_MAX_BIND_BLOCKS },
    };
    for (const auto& l : kLimits) {
        if (strcmp(l.key, key) == 0) {
            *out = l.value;
            return AGES_OK;
        }
    }
    return AGES_ERR_NOT_FOUND;
}

// In the order of ages_gplay_api.
const ages_gplay_api kApi = {
    sizeof(ages_gplay_api), AGES_GPLAY_API_MINOR,
    gp::dict_load, gp::asset_register, gp::asset_unregister, gp::world_create, gp::world_destroy, gp::commands_drain,
    gp::cond_state_create, gp::cond_state_destroy, gp::cond_activate, gp::cond_deactivate, gp::cond_write,
    gp::cond_eval_range, gp::cond_describe, gp::cond_validate,
    gp::target::start, gp::target::release, gp::target::count, gp::target::step_range, gp::target::resolve,
    gp::target::info, gp::target::results,
    gp::interact::session_begin, gp::interact::session_release, gp::interact::sessions_post, gp::interact::slots_post,
    gp::interact::tasks_post, gp::interact::session_info,
    gp::interact::behavior_begin, gp::interact::behavior_end, gp::interact::behavior_stop,
    gp::interact::behaviors_list,
    gp::bind_compat, gp::bind_copy_range,
};

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "gplay", AGES_BUILD_ID, AGES_GPLAY_API_MAJOR, AGES_GPLAY_API_MINOR,
    AGES_GPLAY_STATE_SCHEMA, AGES_GPLAY_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC,
    init, shutdown, gp::state_save, gp::state_load, query_key, &kApi,
};

}  // namespace

AGES_PLUGIN_ENTRY(gplay) { return host_abi_major == AGES_ABI_MAJOR ? &kDesc : nullptr; }
