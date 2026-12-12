// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared internals of ages_sdf: the contract between track A (plugin, bake,
// scene, queries, state) and track B (views: atlas, clipmaps, frame planning).
// Lead-owned: send a diff for changes.
#ifndef AGES_SDF_INTERNAL_HPP
#define AGES_SDF_INTERNAL_HPP

#include "ages/core/hash_map.hpp"
#include "ages/ages_sdf.h"
#include "ages/core/array.hpp"
#include "ages/core/blob.hpp"
#include "ages/core/handle_pool.hpp"
#include "ages/core/host.hpp"

namespace ages::sdf {

struct Bake;          // src/sdf_bake_task.cpp (A)
struct InstanceTree;  // src/sdf_scene.cpp (A)
struct View;          // src/sdf_view.cpp (B)

// A registered asset (a free slot has a null blob). The blob was validated by mesh_register, so every offset
// and index in it may be trusted afterwards.
struct Mesh {
    uint64_t id;                        // chosen by the host
    uint8_t* blob;                      // owned, 8-byte aligned
    uint64_t blob_size;
    const ages_sdf_asset_header* header;  // blob
    const ages_sdf_asset_mip* mips;       // blob + sizeof(header)
    uint32_t users;                     // live instances, all scenes
};

struct Instance {
    ages_sdf_instance_desc desc;
    uint32_t mesh;                      // slot of desc.mesh in the context's meshes
    float bounds_min[3];                // world AABB of the asset bounds
    float bounds_max[3];
};

// A region whose content changed since the previous commit.
struct Box {
    float min[3];
    float max[3];
    uint32_t is_static;                 // touches the mostly-static layer
};

struct Scene {
    ages_sdf_scene_desc desc;           // defaults filled in
    const HashMap64* mesh_ids;          // the context's: id to slot
    Array<Mesh>* mesh_slots;            // the context's
    HandlePool instances;
    Array<Instance> instance_slots;     // indexed by HandlePool::index
    InstanceTree* tree;                 // as of the last commit
    Array<Box> pending;                 // collected until scene_commit
    uint64_t commit_serial;
    HandlePool views;
    View* view_slots[AGES_SDF_MAX_VIEWS];
};

}  // namespace ages::sdf

struct ages_plugin_ctx {
    ages::Host host;
    ages::HandlePool scenes;
    ages::sdf::Scene* scene_slots[AGES_SDF_MAX_SCENES];
    ages::Array<ages::sdf::Mesh> mesh_slots;
    ages::Array<uint32_t> free_mesh_slots;
    ages::HashMap64 mesh_ids;
    // Fixed arrays, not a HandlePool: nothing moves while bake_run runs. Bakes
    // are not part of the saved state.
    uint32_t bake_generation[AGES_SDF_MAX_BAKES];
    ages::sdf::Bake* bake_slots[AGES_SDF_MAX_BAKES];
};

namespace ages::sdf {

// ---- provided by A -----------------------------------------------------------
Scene* scene_from(ages_plugin_ctx* ctx, ages_sdf_scene scene);  // null if stale
// Committed instances whose AABB overlaps the box, ascending slot index.
// Appends to `out`; false when out of memory.
bool scene_overlap(const Scene& scene, const float box_min[3], const float box_max[3], Array<uint32_t>& out);
// Signed distance from a world point to one instance's surface (finest mip in
// the blob), conservative under non-uniform scale (never larger than the true
// distance). Clamped to max_distance.
float instance_distance(const Scene& scene, uint32_t instance_index, const float world_point[3], float max_distance);

// ---- provided by B (src/sdf_view.cpp) ----------------------------------------
// scene_commit hands the changed regions to every view.
void views_on_commit(ages_plugin_ctx& ctx, Scene& scene, const Box* boxes, uint32_t count);
void views_on_mesh_released(ages_plugin_ctx& ctx, Scene& scene, uint32_t mesh_index);
void views_destroy_all(ages_plugin_ctx& ctx, Scene& scene);
// Chunk 'SDFV' payload for one scene's views (A opens and closes the chunk).
bool views_save(const Scene& scene, BlobWriter& writer);
ages_result views_load(ages_plugin_ctx& ctx, Scene& scene, BlobReader& reader);

// Table entries (signatures as in ages_sdf_api).
ages_result AGES_CALL default_view_desc(ages_plugin_ctx* ctx, ages_sdf_view_desc* out);
ages_result AGES_CALL view_create(ages_plugin_ctx* ctx, ages_sdf_scene scene, const ages_sdf_view_desc* desc,
                                  ages_sdf_view* out_view);
ages_result AGES_CALL view_destroy(ages_plugin_ctx* ctx, ages_sdf_scene scene, ages_sdf_view view);
ages_result AGES_CALL view_resources(ages_plugin_ctx* ctx, ages_sdf_scene scene, ages_sdf_view view,
                                     ages_sdf_view_resources* out);
ages_result AGES_CALL view_invalidate(ages_plugin_ctx* ctx, ages_sdf_scene scene, ages_sdf_view view);
ages_result AGES_CALL view_prepare(ages_plugin_ctx* ctx, ages_sdf_scene scene, ages_sdf_view view,
                                   const ages_sdf_frame_input* input, ages_sdf_frame_counts* out_counts);
ages_result AGES_CALL view_write(ages_plugin_ctx* ctx, ages_sdf_scene scene, ages_sdf_view view,
                                 const ages_sdf_frame_buffers* buffers, ages_sdf_gpu_constants* out_constants);
ages_result AGES_CALL view_stats(ages_plugin_ctx* ctx, ages_sdf_scene scene, ages_sdf_view view,
                                 ages_sdf_view_stats* out);

}  // namespace ages::sdf

#endif
