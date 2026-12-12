// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The seam between the plugin table (plugin.cpp) and fracture authoring. Each
// function is the table entry of the same name in ages_destruct.h; ctx is never
// null. builder_stub.cpp implements this until the fracture code replaces it.
#ifndef AGES_DESTRUCT_BUILDER_API_HPP
#define AGES_DESTRUCT_BUILDER_API_HPP

#include "ages/ages_destruct.h"

namespace ages::destruct {

// Set up and tear down ctx->builders.
ages_result builder_context_init(ages_plugin_ctx* ctx);
void builder_context_shutdown(ages_plugin_ctx* ctx);

ages_result AGES_CALL builder_create(ages_plugin_ctx* ctx, const ages_destruct_mesh_desc* mesh, ages_destruct_builder* out_builder);
ages_result AGES_CALL builder_destroy(ages_plugin_ctx* ctx, ages_destruct_builder builder);
ages_result AGES_CALL builder_fracture(ages_plugin_ctx* ctx, ages_destruct_builder builder,
                                       const ages_destruct_fracture_desc* desc, ages_destruct_fracture_report* out_report);
ages_result AGES_CALL builder_sites(ages_plugin_ctx* ctx, ages_destruct_builder builder, const ages_destruct_fracture_desc* desc,
                                    ages_vec3* out_sites, uint32_t capacity, uint32_t* out_count);
ages_result AGES_CALL builder_cluster(ages_plugin_ctx* ctx, ages_destruct_builder builder, const ages_destruct_cluster_desc* desc);
ages_result AGES_CALL builder_edit(ages_plugin_ctx* ctx, ages_destruct_builder builder, const ages_destruct_edit_desc* desc);
ages_result AGES_CALL builder_nodes(ages_plugin_ctx* ctx, ages_destruct_builder builder, ages_destruct_node* out_nodes,
                                    uint32_t capacity, uint32_t* out_count);
ages_result AGES_CALL builder_render_mesh(ages_plugin_ctx* ctx, ages_destruct_builder builder, ages_destruct_render_mesh* mesh);
ages_result AGES_CALL builder_cook(ages_plugin_ctx* ctx, ages_destruct_builder builder, const ages_destruct_cook_desc* desc,
                                   const ages_writer* out);

} // namespace ages::destruct

#endif
