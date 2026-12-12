// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The entries of the ages_ag_api table (and helpers they share), by the file that
// implements them.
#ifndef AGES_AG_API_HPP
#define AGES_AG_API_HPP

#include "src/context.hpp"

namespace ages {
namespace ag {

// graphs.cpp
ages_result AGES_CALL graph_register(ages_plugin_ctx* ctx, uint64_t graph_id, ages_cview blob, uint32_t flags);
ages_result AGES_CALL graph_unregister(ages_plugin_ctx* ctx, uint64_t graph_id);
ages_result AGES_CALL graph_info(ages_plugin_ctx* ctx, uint64_t graph_id, ages_ag_graph_info* out);
ages_result AGES_CALL graph_vertices(ages_plugin_ctx* ctx, uint64_t graph_id, int32_t side, uint32_t first,
                                     uint32_t count, ages_ag_vertex_info* out, uint32_t* out_total);
ages_result AGES_CALL graph_find_vertex(ages_plugin_ctx* ctx, uint64_t graph_id, int32_t side, uint32_t name_id,
                                        uint32_t* out_index);
GraphEntry* graph_lookup(ages_plugin_ctx& ctx, uint64_t graph_id);
void graphs_shutdown(ages_plugin_ctx& ctx);

// instance.cpp
bool instances_init(ages_plugin_ctx& ctx);
void instances_shutdown(ages_plugin_ctx& ctx);
InstanceSlot* instance_lookup(ages_plugin_ctx& ctx, ages_ag_instance instance); // control thread
// New arenas on `plan` for every instance of graph `graph`, switched to at their
// next block boundary. All or nothing.
ages_result instances_live_update(ages_plugin_ctx& ctx, uint32_t graph, Plan* plan);
ages_result AGES_CALL instance_create(ages_plugin_ctx* ctx, const ages_ag_instance_desc* desc,
                                      ages_ag_instance* out);
ages_result AGES_CALL instance_destroy(ages_plugin_ctx* ctx, ages_ag_instance instance);
ages_result AGES_CALL instance_post(ages_plugin_ctx* ctx, const ages_ag_command* commands, uint32_t count);
ages_result AGES_CALL instance_info(ages_plugin_ctx* ctx, ages_ag_instance instance, ages_ag_instance_info* out);
ages_result AGES_CALL collect(ages_plugin_ctx* ctx, uint64_t* out_freed_bytes);

// render.cpp
ages_result AGES_CALL render_range(ages_plugin_ctx* ctx, const ages_ag_render_packet* packet, uint32_t begin,
                                   uint32_t end);

// state.cpp (both MAIN-FENCED for the whole context)
ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

// listener.cpp
ages_result AGES_CALL listener_relative(ages_plugin_ctx* ctx, const ages_ag_listener_query* queries, uint32_t count,
                                        ages_ag_listener_result* out_results);

} // namespace ag
} // namespace ages

#endif
