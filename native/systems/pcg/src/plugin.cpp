// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The plugin ABI of the pcg library: descriptor and function table.
#include "src/internal.hpp"

#ifdef PCG_TEST_STUBS
// The swap test's builds carry the stub nodes (tests/runtime/stub_nodes.cpp).
namespace ages {
namespace pcg {
void register_stubs(NodeRegistry& nodes, DataRegistry& data);
}
}  // namespace ages
#endif

#ifndef PCG_TEST_VARIANT
#define PCG_TEST_VARIANT 0
#endif
// Test-only images for the swap test's refusal checks (never installed):
//   1: writes and reads state schema 2 only; the loader must refuse it at preflight.
//   2: claims schemas 1..2, but its reader understands only schema 2 blobs, as if
//      a format change forgot to raise state_schema_min; it must refuse the
//      schema 1 state at the load-state stage.
#ifndef PCG_TEST_SCHEMA_VARIANT
#define PCG_TEST_SCHEMA_VARIANT 0
#endif
#define PCG_STR2(x) #x
#define PCG_STR(x) PCG_STR2(x)

using namespace ages::pcg;

namespace {

constexpr uint32_t kMaxName = 65536;

ages_result AGES_CALL asset_diagnostics(ages_plugin_ctx* ctx, uint64_t asset_id, ages_pcg_diag* out, uint32_t capacity,
                                        uint32_t* count)
{
    if (!ctx || !count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *count = 0;
    const Asset* a = find_asset(ctx, asset_id);
    if (!a) return AGES_ERR_NOT_FOUND;
    *count = a->diags.size();
    if (capacity < a->diags.size()) return AGES_ERR_BUFFER_TOO_SMALL;
    if (a->diags.size()) memcpy(out, a->diags.data(), a->diags.size() * sizeof *out);
    return AGES_OK;
}

ages_result AGES_CALL name_register(ages_plugin_ctx* ctx, const char* utf8, uint32_t* out_id)
{
    if (!ctx || !utf8 || !out_id) return AGES_ERR_INVALID_ARG;
    uint32_t length = 0;
    while (length < kMaxName && utf8[length]) ++length;
    if (length == kMaxName) return AGES_ERR_INVALID_ARG;
    *out_id = ctx->names.intern(utf8, length);
    return AGES_OK;
}

// A string id lives in its world; names may be registered or generated.
ages_result AGES_CALL strings_get(ages_plugin_ctx* ctx, ages_pcg_world world, uint32_t id, uint32_t is_string, char* out,
                                  uint32_t capacity, uint32_t* out_length)
{
    if (!ctx || !out_length || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *out_length = 0;
    const World* w = find_world(ctx, world);
    if (!w && is_string) return AGES_ERR_INVALID_HANDLE;
    const char* text = w ? w->strings.find(id) : nullptr;
    if (!text && !is_string) text = ctx->names.find(id);
    if (!text) return AGES_ERR_NOT_FOUND;
    const uint32_t length = uint32_t(strlen(text));
    *out_length = length;
    if (capacity) {
        const uint32_t n = length < capacity - 1 ? length : capacity - 1;
        memcpy(out, text, n);
        out[n] = 0;
    }
    return AGES_OK;
}

ages_result AGES_CALL pcg_init(const ages_host_api* api, ages_plugin_ctx** out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    *out = nullptr;
    if (!api || api->size < sizeof *api || api->version < AGES_HOST_API_VERSION || !api->space || !api->mem_alloc ||
        !api->mem_free || !api->time_ns)
        return AGES_ERR_INVALID_ARG;
    const ages::Host host(api);
    ages_plugin_ctx* ctx = host.create<ages_plugin_ctx>(host);
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    register_nodes(ctx->nodes);
    register_data_kinds(ctx->data);
#ifdef PCG_TEST_STUBS
    register_stubs(ctx->nodes, ctx->data);
#endif
    *out = ctx;
    return AGES_OK;
}

void AGES_CALL pcg_shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    state_clear(ctx);
    asset_free_all(ctx);
    const ages::Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL pcg_query(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    static const struct {
        const char* key;
        int64_t value;
    } limits[] = {
        {"max_worlds", AGES_PCG_MAX_WORLDS},
        {"max_generators", AGES_PCG_MAX_GENERATORS},
        {"max_sources", AGES_PCG_MAX_SOURCES},
        {"max_source_tags", AGES_PCG_MAX_SOURCE_TAGS},
        {"max_grid_levels", AGES_PCG_MAX_GRID_LEVELS},
        {"max_points_per_data", AGES_PCG_MAX_POINTS_PER_DATA},
        {"max_custom_floats", AGES_PCG_MAX_CUSTOM_FLOATS},
        {"max_graph_nodes", AGES_PCG_MAX_GRAPH_NODES},
        {"default_wave_items", AGES_PCG_DEFAULT_WAVE_ITEMS},
    };
    for (const auto& limit : limits) {
        if (strcmp(key, limit.key) != 0) continue;
        *out = limit.value;
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

const ages_pcg_api kApi = {
    sizeof(ages_pcg_api),
    AGES_PCG_API_MINOR,
    asset_register,
    asset_unregister,
    asset_diagnostics,
    world_create,
    world_destroy,
    source_set,
    source_remove,
    generator_create,
    generator_update,
    generator_destroy,
    generator_request,
    generator_info,
    gen_sources_set,
    exec_begin,
    exec_run_range,
    exec_end,
    exec_run_blocking,
    queries_fetch,
    queries_submit,
    events_drain,
    batch_info,
    batch_read,
    inspect_set,
    inspect_data,
    inspect_attributes,
    inspect_points,
    inspect_values,
    node_stats,
    name_register,
    strings_get,
};

#if PCG_TEST_SCHEMA_VARIANT == 2
ages_result AGES_CALL strict_state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    if (!ctx || !blob || size < sizeof(ages_state_header)) return AGES_ERR_CORRUPT_DATA;
    uint8_t* copy = ctx->host.alloc<uint8_t>(size);
    if (!copy) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(copy, blob, size_t(size));
    ages_state_header header;
    memcpy(&header, copy, sizeof header);
    header.schema = 2;  // the CRC covers only the chunks
    memcpy(copy, &header, sizeof header);
    const ages_result r = state_load(ctx, copy, size);
    ctx->host.free(copy);
    return r;
}
#define PCG_DESC_STATE_LOAD strict_state_load
#else
#define PCG_DESC_STATE_LOAD state_load
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc),
    AGES_PLUGIN_DESC_VERSION,
    AGES_ABI_MAJOR,
    AGES_ABI_MINOR,
    "pcg",
    "pcg 1.0 variant " PCG_STR(PCG_TEST_VARIANT),
    AGES_PCG_API_MAJOR,
    AGES_PCG_API_MINOR,
    PCG_TEST_SCHEMA_VARIANT ? 2u : AGES_PCG_STATE_SCHEMA,
    PCG_TEST_SCHEMA_VARIANT == 1 ? 2u : AGES_PCG_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DEBUG_SNAPSHOT,
    pcg_init,
    pcg_shutdown,
    state_save,
    PCG_DESC_STATE_LOAD,
    pcg_query,
    &kApi,
};

}  // namespace

AGES_PLUGIN_ENTRY(pcg)
{
    return host_abi_major == AGES_ABI_MAJOR ? &kDesc : nullptr;
}
