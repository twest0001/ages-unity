// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// What src/ calls in epic/solver: the bridge to ages_physcore's cooking and blob
// entry points, the world step and the per-world collision state. src/ includes no
// other epic header than epic/include; the implementations are in epic/solver/.
// Everything is in internal units; src/ converts at the ABI.
#ifndef AGES_PHYS_SRC_SOLVER_API_HPP
#define AGES_PHYS_SRC_SOLVER_API_HPP

#include "ages/core/blob.hpp"
#include "world.hpp"

namespace ages {
namespace phys {

// ---- geometry assets (ANY for cooking, MAIN for open/close) ---------------------
ages_result asset_open(const ages_host_api* host, const void* blob /* 16-byte aligned, kept alive */, uint64_t size,
                       GeometryAsset& out);
void asset_close(const ages_host_api* host, GeometryAsset& asset);
// Shape-local triangles, scale 1. Null arrays: counts only.
ages_result asset_triangles(const GeometryAsset& asset, Vec3f* points, uint32_t* indices, uint32_t* out_point_count,
                            uint32_t* out_index_count);
// Material index of a mesh triangle or height-field face; -1 when there is none.
int32_t geom_face_material(const GeomRef& geom, int32_t face_index);

ages_result asset_cook_convex(const ages_host_api* host, const Vec3f* points, uint32_t count, Real margin /* <0: default */,
                              uint32_t flags, Array<uint8_t>& out_blob);
ages_result asset_cook_mesh(const ages_host_api* host, const Vec3f* points, uint32_t point_count, const uint32_t* indices,
                            uint32_t index_count, const uint16_t* face_materials, uint32_t flags, Array<uint8_t>& out_blob);
ages_result asset_cook_heightfield(const ages_host_api* host, uint32_t rows, uint32_t cols, const float* heights,
                                   const uint8_t* cell_materials, Real row_spacing, Real col_spacing, const Vec3& forward,
                                   const Vec3& right, const Vec3& up, uint32_t flags, Array<uint8_t>& out_blob);

// 5.9 FMassProperties combine of per-shape properties (shape_local has scale 1).
bool shapes_combine_mass(const MassProperties* props, const RigidTransform3* shape_local, uint32_t count,
                         MassProperties& out);

// ---- per-world collision state (MAIN unless noted) --------------------------------
CollisionState* collision_state_new(World& world);   // null on out of memory
void collision_state_delete(CollisionState* state);  // nullptr is allowed
// Drops every constraint and probe pair of the body (destroy, new shapes, teleport,
// disable); touching pairs get their END events.
void collision_remove_body(World& world, uint32_t slot);
// Forgets cached manifolds and friction anchors of the body's pairs (teleport);
// touching state is kept, so no events.
void collision_reset_body(World& world, uint32_t slot);
void collision_wake_neighbours(World& world, uint32_t slot);   // wakes bodies in contact with it
void collision_shift_origin(World& world, const Vec3& offset);

// READ. Values in internal units; ordered by (body0, body1, shape0, shape1).
uint64_t collision_contacts(const World& world, ages_phys_contact* out, uint64_t capacity);   // returns the total
uint64_t collision_debug_points(const World& world, ages_phys_debug_point* out, uint64_t capacity, uint32_t stride);

// ---- step (MAIN) --------------------------------------------------------------------
ages_result evolution_step(World& world, Real dt, uint32_t substeps);

// ---- hot-swap state (PCOL) ----------------------------------------------------------
// One call per world in world-id order, between the caller's chunk begin/end.
// Islands are rebuilt every step; their sleep counters are saved with the bodies.
bool collision_save(const World& world, BlobWriter& writer);
ages_result collision_load(World& world, BlobReader& reader);
// The touching pairs (PEVT). With `create`, PCOL was not usable and the records
// are made from this list, so begin events don't repeat.
bool collision_save_touching(const World& world, BlobWriter& writer);
ages_result collision_load_touching(World& world, BlobReader& reader, bool create);

}  // namespace phys
}  // namespace ages

#endif  // AGES_PHYS_SRC_SOLVER_API_HPP
