// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "cloth" system library: descriptor, function table and query.
#include <string.h>

#include "context.hpp"

namespace ages {
namespace cloth {

const ages_cloth_api kClothApi = {
    sizeof(ages_cloth_api), AGES_CLOTH_API_MINOR,
    api_config_default, cloth_asset_cook, cloth_binding_cook,
    api_asset_register, api_asset_unregister, api_asset_info,
    api_instance_create, api_instance_destroy, api_instance_set_config, api_instance_set_colliders,
    api_instances_command,
    api_step_range, api_step, cloth_deform_range,
    api_instance_info, api_instance_read_particles, api_debug_lines, api_stats,
    api_instance_set_pins, api_instance_read_pins, api_instance_set_tearing, api_instance_read_tears,
    api_instance_tear_edges, api_instance_write_particles,
};

namespace {

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out) { return context_init(host, out); }
void AGES_CALL shutdown(ages_plugin_ctx* ctx) { context_shutdown(ctx); }

ages_result AGES_CALL query(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    static const struct {
        const char* key;
        int64_t value;
    } kLimits[] = {
        {"max_instances", AGES_CLOTH_MAX_INSTANCES},
        {"max_particles", AGES_CLOTH_MAX_PARTICLES},
        {"max_render_vertices", AGES_CLOTH_MAX_RENDER_VERTICES},
        {"max_bones", AGES_CLOTH_MAX_BONES},
        {"max_colliders", AGES_CLOTH_MAX_COLLIDERS},
        {"max_world_colliders", AGES_CLOTH_MAX_WORLD_COLLIDERS},
        {"max_substeps", AGES_CLOTH_MAX_SUBSTEPS},
        {"max_iterations", AGES_CLOTH_MAX_ITERATIONS},
        {"max_pins", AGES_CLOTH_MAX_PINS},
        {"max_tears_per_step", AGES_CLOTH_MAX_TEARS_PER_STEP},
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

// AGES_CAP_DETERMINISTIC stays off until the cross-OS comparison passes (DESIGN 10.2).
const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "cloth", AGES_BUILD_ID, AGES_CLOTH_API_MAJOR, AGES_CLOTH_API_MINOR,
    AGES_CLOTH_STATE_SCHEMA, AGES_CLOTH_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_HOST_PARALLEL,
    init, shutdown, api_state_save, api_state_load, query, &kClothApi,
};

}  // namespace
}  // namespace cloth
}  // namespace ages

AGES_PLUGIN_ENTRY(cloth)
{
    return host_abi_major == AGES_ABI_MAJOR ? &ages::cloth::kDesc : nullptr;
}
