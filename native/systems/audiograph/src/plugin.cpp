// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ages_plugin_get, the descriptor and the API table of the audiograph system.
#include <string.h>

#include "src/api.hpp"
#include "src/slots.hpp"

namespace ages {
namespace ag {
namespace {

constexpr uint32_t kFenceReserveFrames = 4096; // at 48 kHz (DESIGN section 8.1)

void AGES_CALL ag_shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    instances_shutdown(*ctx);
    graphs_shutdown(*ctx);
    ctx->buffers.shutdown();
    ctx->catalog.shutdown();
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL ag_init(const ages_host_api* api, ages_plugin_ctx** out_ctx)
{
    if (!api || !out_ctx || api->version < AGES_HOST_API_VERSION || api->size < sizeof(ages_host_api) ||
        !api->mem_alloc || !api->mem_free || !api->space)
        return AGES_ERR_INVALID_ARG;
    *out_ctx = nullptr;
    const Host host(api);
    if (!catalog_self_check(host)) return AGES_ERR_INTERNAL;
    ages_plugin_ctx* ctx = host.create<ages_plugin_ctx>(host);
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    if (!ctx->catalog.init(host) || !ctx->buffers.init(host) || !instances_init(*ctx)) {
        ag_shutdown(ctx);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    *out_ctx = ctx;
    return AGES_OK;
}

ages_result AGES_CALL ag_query(ages_plugin_ctx* ctx, const char* key, int64_t* out_value)
{
    if (!ctx || !key || !out_value) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_instances")) *out_value = AGES_AG_MAX_INSTANCES;
    else if (!strcmp(key, "max_graphs")) *out_value = AGES_AG_MAX_GRAPHS;
    else if (!strcmp(key, "max_buffers")) *out_value = AGES_AG_MAX_BUFFERS;
    else if (!strcmp(key, "max_block_frames")) *out_value = AGES_AG_MAX_BLOCK_FRAMES;
    else if (!strcmp(key, "op_count")) *out_value = catalog_count();
    else if (!strcmp(key, "fence_reserve_frames")) *out_value = kFenceReserveFrames;
    else if (!strcmp(key, "state_bytes_estimate")) {
        uint64_t bytes = 0;
        for (uint32_t i = 0; i < ctx->handles.size(); ++i)
            bytes += ctx->instances[ctx->handles.index_at(i)].latest->bytes;
        *out_value = (int64_t)bytes;
    }
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

// ---- buffers ---------------------------------------------------------------------
ages_result AGES_CALL ag_buffer_register(ages_plugin_ctx* ctx, uint64_t id, const ages_ag_buffer_desc* desc)
{
    return ctx ? ctx->buffers.register_buffer(id, desc) : AGES_ERR_INVALID_ARG;
}
ages_result AGES_CALL ag_buffer_unregister(ages_plugin_ctx* ctx, uint64_t id)
{
    return ctx ? ctx->buffers.unregister_buffer(id) : AGES_ERR_INVALID_ARG;
}

// ---- catalogue -------------------------------------------------------------------
ages_result AGES_CALL ag_op_count(ages_plugin_ctx* ctx, uint32_t* out_count)
{
    if (!ctx || !out_count) return AGES_ERR_INVALID_ARG;
    *out_count = catalog_count();
    return AGES_OK;
}

ages_result AGES_CALL ag_op_info(ages_plugin_ctx* ctx, uint32_t index, ages_ag_op_info* out)
{
    if (!ctx || !out || out->size < sizeof *out || out->version < AGES_AG_OP_INFO_VERSION) return AGES_ERR_INVALID_ARG;
    const OpDesc* op = catalog_at(index);
    if (!op) return AGES_ERR_NOT_FOUND;
    out->kind_id = ages_name_id(op->name);
    out->op_version = op->op_version;
    out->input_count = op->input_count;
    out->output_count = op->output_count;
    out->flags = op->flags;
    out->_pad0 = 0;
    out->name = op->name;
    out->base_name = op->base_name;
    out->variant = op->variant;
    out->display_name = op->display_name;
    out->category = op->category;
    out->description = op->description;
    return AGES_OK;
}

ages_result AGES_CALL ag_op_vertex(ages_plugin_ctx* ctx, uint32_t index, int32_t side, uint32_t vertex,
                                   ages_ag_op_vertex_info* out)
{
    if (!ctx || !out || out->size < sizeof *out || out->version < AGES_AG_OP_VERTEX_INFO_VERSION ||
        (side != AGES_AG_SIDE_INPUT && side != AGES_AG_SIDE_OUTPUT))
        return AGES_ERR_INVALID_ARG;
    const OpDesc* op = catalog_at(index);
    if (!op) return AGES_ERR_NOT_FOUND;
    const bool input = side == AGES_AG_SIDE_INPUT;
    if (vertex >= (input ? op->input_count : op->output_count)) return AGES_ERR_NOT_FOUND;
    const OpVertex& v = input ? op->inputs[vertex] : op->outputs[vertex];
    out->name_id = ages_name_id(v.name);
    out->type = v.type;
    out->enum_id = v.enum_id;
    out->flags = v.flags;
    out->default_bits = v.default_bits;
    out->name = v.name;
    out->display_name = v.display_name;
    out->description = v.description;
    return AGES_OK;
}

ages_result AGES_CALL ag_enum_entries(ages_plugin_ctx* ctx, uint32_t enum_id, uint32_t first, uint32_t count,
                                      ages_ag_enum_entry* out_entries, uint32_t* out_total)
{
    if (!ctx || !out_total || (count && !out_entries)) return AGES_ERR_INVALID_ARG;
    const EnumDesc* e = catalog_find_enum(enum_id);
    if (!e) return AGES_ERR_NOT_FOUND;
    *out_total = e->entry_count;
    for (uint32_t i = 0; i < count && first + i < e->entry_count && first + i >= first; ++i) {
        const EnumEntryDesc& src = e->entries[first + i];
        out_entries[i] = {src.value, ages_name_id(src.name), src.name, src.display_name};
    }
    return AGES_OK;
}

const ages_ag_api g_api = {
    sizeof(ages_ag_api),
    AGES_AG_API_MINOR,
    graph_register,
    graph_unregister,
    graph_info,
    graph_vertices,
    graph_find_vertex,
    ag_buffer_register,
    ag_buffer_unregister,
    ag_op_count,
    ag_op_info,
    ag_op_vertex,
    ag_enum_entries,
    instance_create,
    instance_destroy,
    instance_post,
    instance_info,
    render_range,
    collect,
    listener_relative,
};

// AGES_AG_TEST_STATE_SCHEMA builds the test-only ages_audiograph_schema2 image
// (tests/swap_refusal.cpp): it writes schema 2 and claims to read 1, but its
// state_load reads only 2, like a format change that forgot its migration.
#ifdef AGES_AG_TEST_STATE_SCHEMA
#define AG_DESC_SCHEMA AGES_AG_TEST_STATE_SCHEMA
#else
#define AG_DESC_SCHEMA AGES_AG_STATE_SCHEMA
#endif

const ages_plugin_desc g_desc = {
    sizeof(ages_plugin_desc),
    AGES_PLUGIN_DESC_VERSION,
    AGES_ABI_MAJOR,
    AGES_ABI_MINOR,
    "audiograph",
    "audiograph 1.0",
    AGES_AG_API_MAJOR,
    AGES_AG_API_MINOR,
    AG_DESC_SCHEMA,
    AGES_AG_STATE_SCHEMA,
    AGES_CAP_BATCH_JOBS | AGES_CAP_STATE_SAVE,
    ag_init,
    ag_shutdown,
    state_save,
    state_load,
    ag_query,
    &g_api,
};

} // namespace
} // namespace ag
} // namespace ages

AGES_PLUGIN_ENTRY(audiograph) { return host_abi_major == AGES_ABI_MAJOR ? &ages::ag::g_desc : 0; }
