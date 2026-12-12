// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The plugin descriptor, function table, configuration and limits.
#include <string.h>

#include "CompGeom/ExactPredicates.h"
#include "ops_internal.hpp"

namespace ages {
namespace geom {
namespace {

ages_result AGES_CALL config_set(ages_plugin_ctx* ctx, const ages_geom_config* config)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_struct(config, AGES_GEOM_CONFIG_VERSION);
    if (r != AGES_OK) return r;
    if ((config->facing != AGES_GEOM_FACING_AB_AC && config->facing != AGES_GEOM_FACING_AC_AB) ||
        (config->uv_origin != AGES_GEOM_UV_ORIGIN_BOTTOM_LEFT && config->uv_origin != AGES_GEOM_UV_ORIGIN_TOP_LEFT) ||
        config->flags != 0) {
        return AGES_ERR_INVALID_ARG;
    }
    ctx->config = *config;
    ctx->config.size = sizeof(ctx->config);
    return AGES_OK;
}

// The ported code allocates through one host per image (ages_plugin.h: one
// context per loaded library image).
bool g_has_context = false;

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out_ctx)
{
    if (!host || !out_ctx || host->size < sizeof(*host)) return AGES_ERR_INVALID_ARG;
    *out_ctx = nullptr;
    if (g_has_context) return AGES_ERR_STATE;
    ages::portcore::set_host(host);
    ages::geom::ExactPredicates::GlobalInit();
    *out_ctx = ages::Host(host).create<ages_plugin_ctx>(ages::Host(host));
    if (!*out_ctx) {
        ages::portcore::set_host(nullptr);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    g_has_context = true;
    return AGES_OK;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    clear_objects(ctx);
    const ages::Host host = ctx->host;
    host.destroy(ctx);
    ages::portcore::set_host(nullptr);  // frees the name table
    g_has_context = false;
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out_value)
{
    if (!ctx || !key || !out_value) return AGES_ERR_INVALID_ARG;
    static const struct {
        const char* key;
        int64_t value;
    } kLimits[] = {
        {"max_uv_layers", AGES_GEOM_MAX_UV_LAYERS}, {"max_vertices", AGES_GEOM_MAX_VERTICES},
        {"max_triangles", AGES_GEOM_MAX_TRIANGLES}, {"max_meshes", AGES_GEOM_MAX_MESHES},
        {"max_grid_cells", AGES_GEOM_MAX_GRID_CELLS},
    };
    if (strcmp(key, "state_bytes_estimate") == 0) {
        *out_value = static_cast<int64_t>(state_bytes_estimate(ctx));
        return AGES_OK;
    }
    for (const auto& l : kLimits) {
        if (strcmp(l.key, key) == 0) {
            *out_value = l.value;
            return AGES_OK;
        }
    }
    return AGES_ERR_NOT_FOUND;
}

const ages_geom_api kApi = {
    sizeof(ages_geom_api), AGES_GEOM_API_MINOR,
    config_set,
    api::mesh_create, api::mesh_destroy, api::mesh_list,
    api::mesh_set_arrays, api::mesh_set_primitive, api::mesh_copy, api::mesh_append,
    api::mesh_transform, api::mesh_compact, api::mesh_fill_triangles,
    api::mesh_info, api::mesh_check, api::mesh_export_counts, api::mesh_export,
    api::spatial_create, api::spatial_destroy, api::spatial_build, api::query_range,
    api::op_boolean, api::op_self_union, api::op_plane_cut, api::op_fill_holes, api::op_weld,
    api::op_orient, api::op_components, api::op_extract, api::op_convex_hull, api::op_simplify,
    api::op_remesh, api::op_normals, api::op_tangents, api::op_unwrap, api::op_pack_uvs,
    api::op_marching_cubes, api::op_solidify, api::op_morphology, api::op_sdf,
};

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "geom", AGES_BUILD_ID, AGES_GEOM_API_MAJOR, AGES_GEOM_API_MINOR,
    AGES_GEOM_STATE_SCHEMA, AGES_GEOM_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS,
    init, shutdown, api::state_save, api::state_load, query_key, &kApi,
};

}  // namespace
}  // namespace geom
}  // namespace ages

AGES_PLUGIN_ENTRY(geom) { return host_abi_major == AGES_ABI_MAJOR ? &ages::geom::kDesc : nullptr; }
