// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/TriangleMesh.h, SegmentMesh.h;
//   Engine/Source/Runtime/ClothingSystemRuntimeCommon/Public/ClothPhysicalMeshData.h, ClothTetherData.h,
//   ClothLODData.h, Utils/ClothingMeshUtils.h;
//   Engine/Source/Runtime/Engine/Public/SkeletalMeshTypes.h (FMeshToMeshVertData);
//   Engine/Plugins/ChaosCloth/Source/ChaosCloth/Private/ChaosCloth/ChaosClothingSimulationMesh.cpp
//   (SkinPhysicsMesh, WrapDeformLOD)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// cloth internal contract (lead-owned). The seam between Track C (mesh, skinning,
// render mapping, cook) and Track A (solver). Track C produces a cooked asset
// (CLTH blob) and binding (CRBD blob); asset_view.hpp is the read-only view of
// them; these are the algorithms both sides call. No allocation in the per-frame
// functions (skin_sim_mesh, wrap_deform); cook functions allocate through the
// host allocator only.
#ifndef AGES_CLOTH_MESH_HPP
#define AGES_CLOTH_MESH_HPP

#include "ages/cloth/particles.hpp"

namespace ages {
namespace cloth {

constexpr int32_t kMaxInfluencesPerRenderVertex = 5;  // 5.9 NumInfluencesPerVertex in the multiple-influence path
constexpr int32_t kMaxTethersPerParticle = 4;         // FClothTetherData MaxNumAttachments

struct Tri {
    int32_t v[3];
};

// Topology derived from the triangle list (5.9 FTriangleMesh: GetUniqueAdjacentPoints,
// GetUniqueAdjacentElements, GetPointToTriangleMap, the segment mesh for edges, and
// the bending element lists the spring/bending constraints take). Built at cook time,
// stored in the CLTH blob, never rebuilt per frame.
struct TriangleMeshView {
    View<const Tri> elements;
    View<const int32_t> edges;            // pairs (SegmentMesh), sorted, unique
    View<const int32_t> bending_elements; // 4 indices per crossing edge (GetUniqueAdjacentElements order)
    View<const int32_t> crossing_edges;   // pairs: the opposite vertices of each bending element
    View<const int32_t> point_to_triangle_offsets;  // CSR, size particle_count + 1
    View<const int32_t> point_to_triangle;
};

// 5.9 FClothVertBoneData (12 influences).
struct BoneInfluence {
    uint16_t bones[12];
    Real weights[12];
    int32_t count;
};

// Skinning matrix (5.9 RefToLocals entry, FMatrix44f without the projective row):
// inverse bind pose (asset IBND) then the step's component-space bone transform,
// then component -> solver space, composed as matrices so bind-pose scale is exact.
struct SkinMatrix {
    Matrix33 linear;
    Vec3 translation;
    Vec3 transform_position(const Vec3& p) const { return linear * p + translation; }
    Vec3 transform_vector(const Vec3& v) const { return linear * v; }
};
SkinMatrix make_skin_matrix(const RigidTransform3& inverse_bind, const RigidTransform3& bone, const RigidTransform3& to_solver);

// CPU linear-blend skinning of the sim mesh into solver space (5.9
// FClothingSimulationMesh::SkinPhysicsMesh). Writes positions and unit normals;
// range-friendly ([begin, end) vertices) so large meshes split through parallel_chunks.
void skin_sim_mesh(View<const Vec3> ref_positions, View<const Vec3> ref_normals, View<const BoneInfluence> influences,
                   const SkinMatrix* skin_matrices, int32_t bone_count, int32_t begin, int32_t end, Vec3* out_positions,
                   Vec3* out_normals);

// 5.9 FMeshToMeshVertData, field for field (64 bytes). bary_and_dist.w is the
// offset along the interpolated normal; weight blends the simulated result with
// the skinned render vertex (ComputeVertexContributions).
struct MeshToMeshVertData {
    Real position_bary_and_dist[4];
    Real normal_bary_and_dist[4];
    Real tangent_bary_and_dist[4];
    uint16_t source_mesh_vert_indices[4];  // [3] = skinned share (0 cloth only, 0xFFFF skinned only; Track C cook)
    Real weight;
    uint32_t padding;
};
static_assert(sizeof(MeshToMeshVertData) == 64, "MeshToMeshVertData layout");

// Render write-back for one LOD (5.9 WrapDeformLOD + the skin-cache blend): for each
// render vertex, position = sum over influences of (P_i*bary + N_i*dist), normal and
// tangent from their bary-and-dist points minus the position, then lerp to the skinned
// render vertex by (1 - weight). Single-influence: one entry per vertex; multiple:
// influence_count entries per vertex, weights summed to 1. All values in the
// space the caller asks for (component or world, converted out of internal units by
// the caller through units.hpp). Range-friendly: [begin, end) render vertices.
struct WrapDeformInput {
    View<const MeshToMeshVertData> mapping;
    int32_t influence_count;                   // 1, or kMaxInfluencesPerRenderVertex
    int32_t _pad0;
    const Vec3* sim_positions;
    const Vec3* sim_normals;
    const Vec3* skinned_positions;             // optional (null = no blend), render vertices
    const Vec3* skinned_normals;
    const Vec3* skinned_tangents;
};
void wrap_deform(const WrapDeformInput& in, int32_t begin, int32_t end, Vec3* out_positions, Vec3* out_normals,
                 Vec4* out_tangents);

// Cook-time helpers (Track C). These allocate through the host allocator and run
// in asset_cook / binding_cook (ANY), never in a step.
struct HostAllocator;   // wraps ages_host_api alloc/free (see src/asset_view.hpp)

// 5.9 ClothingMeshUtils::GenerateMeshToMeshVertData. kernel_max_distance <= 0 means
// the single-influence path; max_distances may be empty (no smooth blend to skinned).
int32_t generate_mesh_to_mesh_vert_data(HostAllocator& alloc, View<const Vec3> render_positions,
                                        View<const Vec3> render_normals, View<const Vec4> render_tangents,
                                        View<const Vec3> sim_positions, View<const Vec3> sim_normals,
                                        View<const Tri> sim_triangles, View<const Real> max_distances,
                                        uint32_t smooth_transitions, uint32_t multiple_influences,
                                        Real kernel_max_distance, MeshToMeshVertData* out_mapping);

// 5.9 FClothTetherData::GenerateTethers (Euclidean nearest kinematic, or geodesic via
// Dijkstra over mesh edges), at most kMaxTethersPerParticle per dynamic particle.
struct Tether {
    int32_t kinematic;
    int32_t dynamic;
    Real reference_length;
};
int32_t generate_tethers(HostAllocator& alloc, View<const Vec3> positions, const TriangleMeshView& mesh,
                         View<const Real> max_distances, View<const Real> tether_ends_mask, uint32_t geodesic,
                         Tether* out_tethers, int32_t capacity, int32_t* out_batch_offsets);

}  // namespace cloth
}  // namespace ages

#endif  // AGES_CLOTH_MESH_HPP
