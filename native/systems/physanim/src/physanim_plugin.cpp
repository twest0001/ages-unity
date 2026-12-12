// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "physanim" plugin: descriptor and function table.
#include "physanim_internal.hpp"

namespace ages {
namespace physanim {
namespace {

const ages_physanim_api kApi = {
    sizeof(ages_physanim_api), AGES_PHYSANIM_API_MINOR,
    ragdoll_cook, asset_register, asset_unregister, ragdoll_info,
    instance_create, instance_destroy, instance_layout,
    instance_build_bodies, instance_bind_bodies, instance_build_joints, instance_bind_joints,
    instance_disabled_pairs, instance_unbind,
    space_settings_set, controls_set, multipliers_set, modifiers_set, control_targets_set, kinematic_targets_set,
    profile_apply, blend, react,
    pre_range, post_range,
    instance_recovery, instance_controls,
};

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || !host->space) return AGES_ERR_INVALID_ARG;
    if (!(host->space->meters_per_unit > 0.0f) || !finite(host->space->meters_per_unit)) return AGES_ERR_INVALID_ARG;
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    for (uint32_t i = 0; i < ctx->instance_data.size(); ++i)
        if (ctx->instance_data[i]) delete_instance(ctx, ctx->instance_data[i]);
    free_assets(ctx);
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_instances")) *out = AGES_PHYSANIM_MAX_INSTANCES;
    else if (!strcmp(key, "max_assets")) *out = AGES_PHYSANIM_MAX_ASSETS;
    else if (!strcmp(key, "max_bodies")) *out = AGES_PHYSANIM_MAX_BODIES;
    else if (!strcmp(key, "max_controls")) *out = AGES_PHYSANIM_MAX_CONTROLS;
    else if (!strcmp(key, "commands_per_body")) *out = AGES_PHYSANIM_COMMANDS_PER_BODY;
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    AGES_PHYSANIM_SYSTEM_NAME, AGES_BUILD_ID, AGES_PHYSANIM_API_MAJOR, AGES_PHYSANIM_API_MINOR,
    AGES_PHYSANIM_STATE_SCHEMA, AGES_PHYSANIM_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace
}  // namespace physanim
}  // namespace ages

AGES_PLUGIN_ENTRY(physanim) { return host_abi_major == AGES_ABI_MAJOR ? &ages::physanim::kDesc : nullptr; }
