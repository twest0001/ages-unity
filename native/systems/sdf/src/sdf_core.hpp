// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Declarations shared by track A's files (not part of the A/B contract).
#ifndef AGES_SDF_CORE_HPP
#define AGES_SDF_CORE_HPP

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_sdf_epic.h"
#include "bvh.hpp"
#include "sdf_internal.hpp"

namespace ages::sdf {

// ---- asset (sdf_asset.cpp) ---------------------------------------------------
// Strict check of an untrusted blob held at an 8-byte aligned address.
ages_result asset_validate(const void* blob, uint64_t size);
ages_sdf_epic_field asset_field(const Mesh& mesh, uint32_t mip);

// ---- bake (sdf_bake_task.cpp) ------------------------------------------------
void bake_free(ages_plugin_ctx& ctx, uint32_t slot);
ages_result AGES_CALL default_bake_settings(ages_plugin_ctx* ctx, ages_sdf_bake_settings* out);
ages_result AGES_CALL bake_begin(ages_plugin_ctx* ctx, const ages_sdf_mesh_input* mesh,
                                 const ages_sdf_bake_settings* settings, ages_sdf_bake* out_bake);
ages_result AGES_CALL bake_info(ages_plugin_ctx* ctx, ages_sdf_bake bake, ages_sdf_bake_info* out);
ages_result AGES_CALL bake_run(ages_plugin_ctx* ctx, ages_sdf_bake bake, uint32_t first, uint32_t count);
ages_result AGES_CALL bake_finish(ages_plugin_ctx* ctx, ages_sdf_bake bake, uint64_t* out_blob_size);
ages_result AGES_CALL bake_read(ages_plugin_ctx* ctx, ages_sdf_bake bake, const ages_view* out_blob);
ages_result AGES_CALL bake_destroy(ages_plugin_ctx* ctx, ages_sdf_bake bake);

// ---- scene (sdf_scene.cpp) ----------------------------------------------------
// Creates an empty scene object (no handle). Null when out of memory.
Scene* scene_new(ages_plugin_ctx& ctx, const ages_sdf_scene_desc& desc);
void scene_free(ages_plugin_ctx& ctx, Scene* scene);
// Frees every registered mesh (shutdown).
void meshes_free(ages_plugin_ctx& ctx);
bool instance_desc_valid(const Scene& scene, const ages_sdf_instance_desc& desc);
void instance_set(const Scene& scene, Instance& instance, const ages_sdf_instance_desc& desc);
ages_result scene_commit_now(ages_plugin_ctx& ctx, Scene& scene);

ages_result AGES_CALL scene_create(ages_plugin_ctx* ctx, const ages_sdf_scene_desc* desc, ages_sdf_scene* out_scene);
ages_result AGES_CALL scene_destroy(ages_plugin_ctx* ctx, ages_sdf_scene scene);
ages_result AGES_CALL mesh_register(ages_plugin_ctx* ctx, ages_sdf_mesh mesh, const ages_cview* blob);
ages_result AGES_CALL mesh_release(ages_plugin_ctx* ctx, ages_sdf_mesh mesh);
ages_result AGES_CALL mesh_info(ages_plugin_ctx* ctx, ages_sdf_mesh mesh, ages_sdf_mesh_info* out);
ages_result AGES_CALL instances_create(ages_plugin_ctx* ctx, ages_sdf_scene scene, const ages_sdf_instance_desc* descs,
                                       uint32_t count, ages_sdf_instance* out_instances);
ages_result AGES_CALL instances_destroy(ages_plugin_ctx* ctx, ages_sdf_scene scene, const ages_sdf_instance* instances,
                                        uint32_t count);
ages_result AGES_CALL instances_update(ages_plugin_ctx* ctx, ages_sdf_scene scene, const ages_sdf_instance* instances,
                                       const ages_sdf_instance_desc* descs, uint32_t count);
ages_result AGES_CALL scene_commit(ages_plugin_ctx* ctx, ages_sdf_scene scene);

// ---- queries (sdf_query.cpp) --------------------------------------------------
struct TreeItem {
    uint64_t id;
    Instance instance;  // as committed
};
struct InstanceTree {
    Array<TreeNode> nodes;
    Array<TreeItem> items;  // in leaf order
};
ages_result AGES_CALL query_distance(ages_plugin_ctx* ctx, ages_sdf_scene scene, const ages_vec3* points,
                                     float max_distance, ages_sdf_distance_result* out, uint32_t first, uint32_t count);
ages_result AGES_CALL query_rays(ages_plugin_ctx* ctx, ages_sdf_scene scene, const ages_sdf_ray* rays,
                                 ages_sdf_ray_hit* out, uint32_t first, uint32_t count);

// ---- state (sdf_state.cpp) ----------------------------------------------------
ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

inline bool finite(float v) { return v - v == 0.0f; }

}  // namespace ages::sdf

#endif
