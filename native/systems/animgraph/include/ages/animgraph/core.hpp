// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The line between track A (core) and track C (plugin glue and tests) of
// ages_animgraph. C wraps these in the plugin descriptor and the function table
// of ages_animgraph.h; each function has the semantics and the threading marking
// of the table entry of the same name. Track A implements them.
#ifndef AGES_ANIMGRAPH_CORE_HPP
#define AGES_ANIMGRAPH_CORE_HPP

#include <stdint.h>

#include "ages/ages_animgraph.h"
#include "ages/core/host.hpp"

namespace ages {
namespace animgraph {

struct Context;  // one per loaded library image; defined by track A

// Registers the asset kinds and creates the per-worker scratch. Null if out of
// memory. An invalid host ages_space is logged and replaced, as ages_anim does.
Context* context_create(Host host);
void context_destroy(Context* context);

ages_result asset_register(Context& c, ages_asset_id id, const void* blob, uint64_t size,
                           uint32_t flags);
ages_result asset_unregister(Context& c, ages_asset_id id);
ages_result asset_info(Context& c, ages_asset_id id, ages_asset_info* out);

ages_result blend_profile_cook_entry(Context& c, ages_asset_id skeleton,
                                     const ages_blend_profile_desc* desc, const ages_writer* out);
ages_result blend_space_cook_entry(Context& c, ages_asset_id skeleton,
                                   const ages_blend_space_desc* desc, const ages_writer* out);
ages_result montage_cook_entry(Context& c, ages_asset_id skeleton, const ages_montage_desc* desc,
                               const ages_writer* out);
ages_result graph_cook(Context& c, ages_asset_id skeleton, const ages_anim_graph_desc* desc,
                       const ages_writer* out, ages_ag_diagnostic* diags, uint32_t diag_capacity,
                       uint32_t* diag_count);

ages_result graph_info(Context& c, ages_asset_id graph, ages_anim_graph_info* out);
ages_result graph_param(Context& c, ages_asset_id graph, uint32_t index, ages_ag_param* out);
ages_result blend_space_weights_entry(Context& c, ages_asset_id space, float x, float y,
                                      ages_blend_weight* out, uint32_t capacity,
                                      uint32_t* out_count);
ages_result montage_info_entry(Context& c, ages_asset_id montage, ages_montage_info* out);

ages_result instance_create(Context& c, const ages_animgraph_instance_desc* desc,
                            ages_animgraph_instance* out);
ages_result instance_destroy(Context& c, ages_animgraph_instance instance);
ages_result instance_reset(Context& c, ages_animgraph_instance instance);

ages_result set_params(Context& c, const ages_animgraph_param_cmd* cmds, uint32_t count,
                       uint32_t* out_failed);
ages_result montage_commands(Context& c, const ages_animgraph_montage_cmd* cmds, uint32_t count,
                             uint32_t* out_failed);

void evaluate_range(Context& c, const ages_animgraph_frame* frame, uint32_t begin, uint32_t end,
                    uint32_t worker_index);

ages_result instance_nodes(Context& c, ages_animgraph_instance instance,
                           ages_animgraph_node_state* out, uint32_t capacity, uint32_t* out_count);
ages_result instance_machines(Context& c, ages_animgraph_instance instance,
                              ages_animgraph_machine_state* out, uint32_t capacity,
                              uint32_t* out_count);
ages_result instance_montages(Context& c, ages_animgraph_instance instance,
                              ages_animgraph_montage_state* out, uint32_t capacity,
                              uint32_t* out_count);

// The whole state blob, with ages::BlobWriter / BlobReader (ages/core/blob.hpp,
// system AGES_ANIMGRAPH_SYSTEM_NAME): one AGIN chunk, as anim/src/state.cpp
// does it. Load runs after every asset has been re-registered.
ages_result state_save(Context& c, const ages_writer* out);
ages_result state_load(Context& c, const void* blob, uint64_t size);

}  // namespace animgraph
}  // namespace ages

#endif
