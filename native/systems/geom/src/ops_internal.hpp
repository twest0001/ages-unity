// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Internals shared by the geom entry points (tracks A, B and C): the library
// context, mesh lookup, transactional output and execution control.
#ifndef AGES_GEOM_OPS_INTERNAL_HPP
#define AGES_GEOM_OPS_INTERNAL_HPP

#include "ages/ages_geom.h"
#include "ages/core/handle_pool.hpp"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshOverlay.h"
#include "TransformTypes.h"
#include "Util/ProgressCancel.h"

namespace ages {
namespace geom {

struct MeshObject {
    FDynamicMesh3 Mesh;
    uint64_t User = 0;
    uint64_t Stamp = 0;     // mesh_info.change_stamp
    int32 SpatialRefs = 0;  // spatials naming this mesh
};

struct SpatialObject;  // spatial.cpp
void destroy_spatial_object(const ages::Host& host, SpatialObject* spatial);
SpatialObject* create_spatial_object(const ages::Host& host, ages_geom_mesh mesh, uint32_t flags);
ages_geom_mesh spatial_object_mesh(const SpatialObject* spatial);
uint32_t spatial_object_flags(const SpatialObject* spatial);
// Built for some contents of its mesh (which may have changed since).
bool spatial_object_built(const SpatialObject* spatial);
// The mesh stamp the trees were built from (0 = never); setting it without
// trees marks a loaded spatial stale.
uint64_t spatial_object_built_stamp(const SpatialObject* spatial);
void set_spatial_built_stamp(SpatialObject& spatial, uint64_t stamp);
// (Re)builds the trees for the mesh's current contents.
void build_spatial(SpatialObject& spatial, const MeshObject& mesh);

}  // namespace geom
}  // namespace ages

struct ages_plugin_ctx {
    explicit ages_plugin_ctx(ages::Host h)
        : host(h), mesh_ids(h, AGES_GEOM_MAX_MESHES), spatial_ids(h, AGES_GEOM_MAX_MESHES)
    {
        config.size = sizeof(config);
        config.version = AGES_GEOM_CONFIG_VERSION;
    }

    ages::Host host;
    ages_geom_config config{};
    ages::HandlePool mesh_ids;
    TArray<ages::geom::MeshObject*> meshes;  // by HandlePool::index
    ages::HandlePool spatial_ids;
    TArray<ages::geom::SpatialObject*> spatials;  // by HandlePool::index
    uint64_t next_stamp = 1;
};

namespace ages {
namespace geom {

// Null if the handle is null, destroyed or stale.
MeshObject* find_mesh(const ages_plugin_ctx* ctx, ages_geom_mesh mesh);
SpatialObject* find_spatial(const ages_plugin_ctx* ctx, ages_geom_spatial spatial);
// Frees every mesh and spatial and resets the handle pools.
void clear_objects(ages_plugin_ctx* ctx);
// Gives a mesh whose contents changed its next change stamp. Safe from
// concurrent OBJECT calls.
void touch(ages_plugin_ctx* ctx, MeshObject& mesh);

// The size/version header every ABI struct starts with.
template <class T>
inline ages_result check_struct(const T* s, uint32_t version)
{
    if (!s || s->size < sizeof(T)) return AGES_ERR_INVALID_ARG;
    return s->version == version ? AGES_OK : AGES_ERR_VERSION;
}

// One call's ages_geom_exec: cancel, progress, report and the parallel opt-in.
//
//   Exec exec(c_exec);
//   if (exec.status() != AGES_OK) return exec.status();
//   ... algorithm.Progress = exec.progress(); ...
//   if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;
//   edit.commit();
//   return exec.success();
//
// The report is written when the Exec goes out of scope, on failure too.
class Exec {
public:
    explicit Exec(const ages_geom_exec* exec);
    ~Exec();
    Exec(const Exec&) = delete;
    Exec& operator=(const Exec&) = delete;

    ages_result status() const { return status_; }
    FProgressCancel* progress() { return &progress_; }
    bool cancelled() { return progress_.Cancelled(); }
    void warn(uint32_t bits) { warnings_ |= bits; }
    void count(int i, int64_t v) { counts_[i] = v; }
    void value(int i, double v) { values_[i] = v; }
    // Marks progress complete. AGES_OK, or AGES_GEOM_PARTIAL if warnings were raised.
    ages_result success();

private:
    FProgressCancel progress_;
    ages_geom_report* report_ = nullptr;
    const int32_t* cancel_ = nullptr;
    ages_result status_ = AGES_OK;
    uint32_t warnings_ = 0;
    int64_t counts_[4] = {0, 0, 0, 0};
    double values_[2] = {0, 0};
    bool parallel_ = false;
};

// Transactional output: the operation builds its result in mesh(); commit()
// moves it into the output object. Without commit() the output is untouched, so
// an output that is also an input needs no special case.
class MeshEdit {
public:
    MeshEdit(ages_plugin_ctx* ctx, MeshObject& out) : ctx_(ctx), out_(out) {}
    // Work on a copy of source (for in-place algorithms).
    FDynamicMesh3& start_from(const FDynamicMesh3& source)
    {
        work_ = source;
        return work_;
    }
    FDynamicMesh3& mesh() { return work_; }
    void commit()
    {
        out_.Mesh = MoveTemp(work_);
        touch(ctx_, out_);
    }

private:
    ages_plugin_ctx* ctx_;
    MeshObject& out_;
    FDynamicMesh3 work_;
};

// Enables the attribute set with no layers (Unreal's default adds a UV and a
// normal layer).
void ensure_attributes(FDynamicMesh3& mesh);
// True if two triangles that share no vertex intersect (spatial.cpp).
bool has_self_intersections(const FDynamicMesh3& mesh);
// A host transform (scale, then rotate, then translate). False if not finite or
// the rotation is zero.
bool to_transform(const ages_transform& in, FTransformSRT3d& out);

// Rough size of state_save's blob (query key "state_bytes_estimate").
uint64_t state_bytes_estimate(const ages_plugin_ctx* ctx);

// An overlay element's floats (vector overlays hide the array accessor).
template <int N>
inline void element_values(const TDynamicMeshOverlay<float, N>& overlay, int32 element, float* out)
{
    overlay.GetElement(element, out);
}

/* ---- the function table, by owner ----------------------------------------- */
namespace api {

// handles.cpp
ages_result AGES_CALL mesh_create(ages_plugin_ctx* ctx, uint64_t user, ages_geom_mesh* out_mesh);
ages_result AGES_CALL mesh_destroy(ages_plugin_ctx* ctx, ages_geom_mesh mesh);
ages_result AGES_CALL mesh_list(ages_plugin_ctx* ctx, ages_geom_mesh_entry* out_entries, uint32_t capacity,
                                uint32_t* out_count);
ages_result AGES_CALL spatial_create(ages_plugin_ctx* ctx, ages_geom_mesh mesh, uint32_t flags,
                                     ages_geom_spatial* out_spatial);
ages_result AGES_CALL spatial_destroy(ages_plugin_ctx* ctx, ages_geom_spatial spatial);
// convert_import.cpp, convert_export.cpp, primitives.cpp
ages_result AGES_CALL mesh_set_arrays(ages_plugin_ctx* ctx, ages_geom_mesh mesh, const ages_geom_mesh_desc* desc,
                                      const ages_geom_exec* exec);
ages_result AGES_CALL mesh_export_counts(ages_plugin_ctx* ctx, ages_geom_mesh mesh,
                                         const ages_geom_export_desc* desc, ages_geom_export_counts* out_counts);
ages_result AGES_CALL mesh_export(ages_plugin_ctx* ctx, ages_geom_mesh mesh, const ages_geom_export_desc* desc,
                                  const ages_geom_mesh_out* out);
ages_result AGES_CALL mesh_set_primitive(ages_plugin_ctx* ctx, ages_geom_mesh mesh,
                                         const ages_geom_primitive_desc* desc);
// mesh.cpp
ages_result AGES_CALL mesh_copy(ages_plugin_ctx* ctx, ages_geom_mesh src, ages_geom_mesh dst);
ages_result AGES_CALL mesh_append(ages_plugin_ctx* ctx, ages_geom_mesh dst, ages_geom_mesh src,
                                  const ages_transform* src_to_dst);
ages_result AGES_CALL mesh_transform(ages_plugin_ctx* ctx, ages_geom_mesh mesh, const ages_transform* transform);
ages_result AGES_CALL mesh_compact(ages_plugin_ctx* ctx, ages_geom_mesh mesh);
ages_result AGES_CALL mesh_fill_triangles(ages_plugin_ctx* ctx, ages_geom_mesh mesh, int32_t key, int32_t value);
ages_result AGES_CALL mesh_info(ages_plugin_ctx* ctx, ages_geom_mesh mesh, ages_geom_mesh_info* out_info);
ages_result AGES_CALL mesh_check(ages_plugin_ctx* ctx, ages_geom_mesh mesh, uint32_t flags,
                                 ages_geom_mesh_check* out_check);
// spatial.cpp
ages_result AGES_CALL spatial_build(ages_plugin_ctx* ctx, ages_geom_spatial spatial, const ages_geom_exec* exec);
ages_result AGES_CALL query_range(ages_plugin_ctx* ctx, const ages_geom_query_batch* batch, uint32_t begin,
                                  uint32_t end, uint32_t worker_index);
// state.cpp
ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

// ops_solid.cpp (track B)
ages_result AGES_CALL op_boolean(ages_plugin_ctx* ctx, const ages_geom_boolean_opts* opts, const ages_geom_exec* exec);
ages_result AGES_CALL op_self_union(ages_plugin_ctx* ctx, const ages_geom_self_union_opts* opts,
                                    const ages_geom_exec* exec);
ages_result AGES_CALL op_plane_cut(ages_plugin_ctx* ctx, const ages_geom_plane_cut_opts* opts,
                                   const ages_geom_exec* exec);
ages_result AGES_CALL op_fill_holes(ages_plugin_ctx* ctx, const ages_geom_fill_holes_opts* opts,
                                    const ages_geom_exec* exec);
ages_result AGES_CALL op_weld(ages_plugin_ctx* ctx, const ages_geom_weld_opts* opts, const ages_geom_exec* exec);
ages_result AGES_CALL op_orient(ages_plugin_ctx* ctx, const ages_geom_orient_opts* opts, const ages_geom_exec* exec);
ages_result AGES_CALL op_components(ages_plugin_ctx* ctx, const ages_geom_components_opts* opts,
                                    const ages_geom_exec* exec);
ages_result AGES_CALL op_extract(ages_plugin_ctx* ctx, const ages_geom_extract_opts* opts, const ages_geom_exec* exec);
ages_result AGES_CALL op_convex_hull(ages_plugin_ctx* ctx, const ages_geom_hull_opts* opts,
                                     const ages_geom_exec* exec);
// ops_surface.cpp (track C)
ages_result AGES_CALL op_simplify(ages_plugin_ctx* ctx, const ages_geom_simplify_opts* opts,
                                  const ages_geom_exec* exec);
ages_result AGES_CALL op_remesh(ages_plugin_ctx* ctx, const ages_geom_remesh_opts* opts, const ages_geom_exec* exec);
ages_result AGES_CALL op_normals(ages_plugin_ctx* ctx, const ages_geom_normals_opts* opts, const ages_geom_exec* exec);
ages_result AGES_CALL op_tangents(ages_plugin_ctx* ctx, const ages_geom_tangents_opts* opts,
                                  const ages_geom_exec* exec);
ages_result AGES_CALL op_unwrap(ages_plugin_ctx* ctx, const ages_geom_unwrap_opts* opts, const ages_geom_exec* exec);
ages_result AGES_CALL op_pack_uvs(ages_plugin_ctx* ctx, const ages_geom_pack_opts* opts, const ages_geom_exec* exec);
// ops_voxel.cpp (track B)
ages_result AGES_CALL op_marching_cubes(ages_plugin_ctx* ctx, const ages_geom_marching_cubes_opts* opts,
                                        const ages_geom_exec* exec);
ages_result AGES_CALL op_solidify(ages_plugin_ctx* ctx, const ages_geom_solidify_opts* opts,
                                  const ages_geom_exec* exec);
ages_result AGES_CALL op_morphology(ages_plugin_ctx* ctx, const ages_geom_morphology_opts* opts,
                                    const ages_geom_exec* exec);
ages_result AGES_CALL op_sdf(ages_plugin_ctx* ctx, const ages_geom_sdf_opts* opts, const ages_geom_exec* exec);

}  // namespace api
}  // namespace geom
}  // namespace ages

#endif
