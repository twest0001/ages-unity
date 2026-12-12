// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Convex.h, TriangleMeshImplicitObject.h,
//           HeightField.h, MassProperties.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The cook, blob and mass-property entry points of ages_physcore that are not in the
// lead's contract headers (agreed with Track B). All lengths are internal
// centimetres: the caller converts. Nothing here converts units.
#ifndef AGES_PHYS_CORE_COOK_HPP
#define AGES_PHYS_CORE_COOK_HPP

#include "ages/ages_abi.h"
#include "ages/core/array.hpp"
#include "ages/phys/geometry.hpp"

namespace ages {
namespace phys {

struct ConvexCookInput {
    const Vec3f* points;
    uint32_t count;
    Real margin;       // < 0: library default
    uint32_t flags;    // AGES_PHYS_COOK_*
};
struct MeshCookInput {
    const Vec3f* points;
    uint32_t point_count;
    const uint32_t* indices;          // 3 per triangle
    uint32_t index_count;
    const uint16_t* face_materials;   // one per triangle, or null
    uint32_t flags;
};
struct HeightFieldCookInput {
    uint32_t rows, cols;
    const float* heights;             // rows * cols, row-major, cm
    const uint8_t* cell_materials;    // (rows-1) * (cols-1), or null; 255 = hole
    Real row_spacing, col_spacing;
    Vec3 forward, right, up;          // the host's basis (unit axis vectors)
    uint32_t flags;
};

ages_result cook_convex(const ages_host_api* host, const ConvexCookInput& in, ages::Array<uint8_t>& out_blob);
ages_result cook_mesh(const ages_host_api* host, const MeshCookInput& in, ages::Array<uint8_t>& out_blob);
ages_result cook_heightfield(const ages_host_api* host, const HeightFieldCookInput& in, ages::Array<uint8_t>& out_blob);

// What geometry_register keeps for a validated blob.
struct GeometryView {
    GeomType type;
    uint8_t geom_flags;           // kGeomFlag* to OR into every GeomRef
    const void* data;             // what GeomRef.data points at (inside the blob)
    uint32_t vertex_count;
    uint32_t face_count;          // hull faces, triangles or cells
    Real margin;
    AABB3 bounds;                 // shape-local, scale 1
    MassProperties mass;          // at density 1 kg/cm^3
    uint64_t content_hash;        // FNV-1a-64 of the payload
};

// Validates an untrusted blob (cook/validate.cpp). The blob must be 16-byte aligned
// and stay alive and unchanged while the view is used.
ages_result geometry_blob_open(const ages_host_api* host, const void* blob, uint64_t size, GeometryView& out);
void geometry_blob_close(const ages_host_api* host, GeometryView& view);

// Shape-local triangles, scale 1. Pass null arrays to get the counts.
ages_result geometry_triangles(const GeometryView& view, Vec3f* points, uint32_t* indices, uint32_t* out_point_count,
                               uint32_t* out_index_count);

// Material index of a mesh triangle or height-field face; -1 when there is none.
int32_t geom_face_material_index(const GeomRef& g, int32_t face_index);

// FMassProperties Combine + TransformToLocalSpace. shape_local has scale 1.
bool combine_mass_properties(const MassProperties* shape_props, const RigidTransform3* shape_local, uint32_t count,
                             MassProperties& out);

}  // namespace phys
}  // namespace ages

#endif
