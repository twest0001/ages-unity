// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Plugin descriptor, context lifetime and named limits.
#include <string.h>

#include "api.hpp"
#include "joints_api.hpp"
#include "parallel.hpp"
#include "query.hpp"
#include "state.hpp"
#include "validate.hpp"

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID "dev"
#endif

namespace ages {
namespace phys {
namespace {

void context_free(ages_plugin_ctx* ctx)
{
    Context& c = ctx->context;
    context_clear_worlds(c);
    geometry_release_all(c);
    char_query_registry_delete(c.char_queries);
    const Host host = c.host;
    host.destroy(ctx);
}

ages_result AGES_CALL phys_init(const ages_host_api* api, ages_plugin_ctx** out_ctx)
{
    if (!api || !out_ctx) return AGES_ERR_INVALID_ARG;
    *out_ctx = nullptr;
    if (api->size < sizeof(ages_host_api) || !api->mem_alloc || !api->mem_free || !api->space) return AGES_ERR_INVALID_ARG;
    const ages_space& space = *api->space;
    if (!(space.meters_per_unit > 0) || !finite_f(space.meters_per_unit) || !finite_v(space.up) ||
        !finite_v(space.forward) || !finite_v(space.right))
        return AGES_ERR_INVALID_ARG;

    const Host host(api);
    ages_plugin_ctx* ctx = host.create<ages_plugin_ctx>();
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    Context& c = ctx->context;
    c.host = host;
    c.units = Units::from_space(space);
    c.up = Units::dir_in(space.up);
    c.forward = Units::dir_in(space.forward);
    c.right = Units::dir_in(space.right);
    c.world_pool.init(host, AGES_PHYS_MAX_WORLDS);
    c.worlds.init(host);
    c.geometry_index.init(host);
    c.geometries.init(host);
    c.material_index.init(host);
    c.materials.init(host);
    c.free_materials.init(host);
    context_init_materials(c);
    c.char_queries = char_query_registry_new(api);
    if (c.materials.empty() || !c.char_queries) {
        context_free(ctx);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    *out_ctx = ctx;
    return AGES_OK;
}

void AGES_CALL phys_shutdown(ages_plugin_ctx* ctx)
{
    if (ctx) context_free(ctx);
}

ages_result AGES_CALL phys_state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    return ctx && out && out->write ? state_save(ctx->context, out) : AGES_ERR_INVALID_ARG;
}
ages_result AGES_CALL phys_state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    return ctx && blob ? state_load(ctx->context, blob, size) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL phys_query_key(ages_plugin_ctx*, const char* key, int64_t* out)
{
    if (!key || !out) return AGES_ERR_INVALID_ARG;
    const struct {
        const char* name;
        int64_t value;
    } keys[] = {
        {"max_worlds", AGES_PHYS_MAX_WORLDS},
        {"max_bodies", AGES_PHYS_MAX_BODIES},
        {"max_joints", AGES_PHYS_MAX_JOINTS},
        {"max_shapes_per_body", AGES_PHYS_MAX_SHAPES_PER_BODY},
        {"max_substeps", AGES_PHYS_MAX_SUBSTEPS},
        {"cook_version_convex", 1},
        {"cook_version_mesh", 1},
        {"cook_version_heightfield", 1},
        {"internal_units_per_meter", 100},
    };
    for (const auto& k : keys) {
        if (strcmp(key, k.name) == 0) {
            *out = k.value;
            return AGES_OK;
        }
    }
    return AGES_ERR_NOT_FOUND;
}

// AGES_PHYS_TEST_STATE_SCHEMA builds the test-only ages_phys_schema2 image
// (CMakeLists.txt, tests/swap_refusal.cpp): it writes and reads only that schema
// but claims to read from AGES_PHYS_STATE_SCHEMA, like a format change that forgot
// its migration.
#ifdef AGES_PHYS_TEST_STATE_SCHEMA
#define PHYS_DESC_SCHEMA AGES_PHYS_TEST_STATE_SCHEMA
#else
#define PHYS_DESC_SCHEMA AGES_PHYS_STATE_SCHEMA
#endif

const ages_plugin_desc kDesc = {
    uint32_t(sizeof(ages_plugin_desc)),
    AGES_PLUGIN_DESC_VERSION,
    AGES_ABI_MAJOR,
    AGES_ABI_MINOR,
    "phys",
    AGES_BUILD_ID,
    AGES_PHYS_API_MAJOR,
    AGES_PHYS_API_MINOR,
    PHYS_DESC_SCHEMA,
    AGES_PHYS_STATE_SCHEMA,
    kCapabilities,
    phys_init,
    phys_shutdown,
    phys_state_save,
    phys_state_load,
    phys_query_key,
    &kPhysApi,
};

}  // namespace
}  // namespace phys
}  // namespace ages

AGES_PLUGIN_ENTRY(phys)
{
    return host_abi_major == AGES_ABI_MAJOR ? &ages::phys::kDesc : nullptr;
}
