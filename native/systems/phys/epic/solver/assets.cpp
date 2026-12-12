// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/ImplicitObject.h, MassProperties.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: the bridge from src/ (which includes only epic/include) to the cook, blob
// and mass-property entry points of ages_physcore.
#include "cook/cook.hpp"
#include "solver_api.hpp"

namespace ages {
namespace phys {

ages_result asset_open(const ages_host_api* host, const void* blob, uint64_t size, GeometryAsset& out)
{
    out = GeometryAsset{};
    Host h(host);
    GeometryView* view = h.alloc<GeometryView>(1, AGES_MEM_ASSET);
    if (!view) return AGES_ERR_OUT_OF_MEMORY;
    *view = GeometryView{};
    const ages_result r = geometry_blob_open(host, blob, size, *view);
    if (r != AGES_OK) {
        h.free(view);
        return r;
    }
    out.type = view->type;
    out.geom_flags = view->geom_flags;
    out.data = view->data;
    out.vertex_count = view->vertex_count;
    out.face_count = view->face_count;
    out.margin = view->margin;
    out.bounds = view->bounds;
    out.mass = view->mass;
    out.content_hash = view->content_hash;
    out.view = view;
    return AGES_OK;
}

void asset_close(const ages_host_api* host, GeometryAsset& asset)
{
    if (!asset.view) return;
    GeometryView* view = static_cast<GeometryView*>(asset.view);
    geometry_blob_close(host, *view);
    Host(host).free(view);
    asset.view = nullptr;
}

ages_result asset_triangles(const GeometryAsset& asset, Vec3f* points, uint32_t* indices, uint32_t* out_point_count,
                            uint32_t* out_index_count)
{
    return geometry_triangles(*static_cast<const GeometryView*>(asset.view), points, indices, out_point_count,
                              out_index_count);
}

int32_t geom_face_material(const GeomRef& geom, int32_t face_index)
{
    return geom_face_material_index(geom, face_index);
}

ages_result asset_cook_convex(const ages_host_api* host, const Vec3f* points, uint32_t count, Real margin,
                              uint32_t flags, Array<uint8_t>& out_blob)
{
    const ConvexCookInput in = {points, count, margin, flags};
    return cook_convex(host, in, out_blob);
}

ages_result asset_cook_mesh(const ages_host_api* host, const Vec3f* points, uint32_t point_count, const uint32_t* indices,
                            uint32_t index_count, const uint16_t* face_materials, uint32_t flags, Array<uint8_t>& out_blob)
{
    const MeshCookInput in = {points, point_count, indices, index_count, face_materials, flags};
    return cook_mesh(host, in, out_blob);
}

ages_result asset_cook_heightfield(const ages_host_api* host, uint32_t rows, uint32_t cols, const float* heights,
                                   const uint8_t* cell_materials, Real row_spacing, Real col_spacing, const Vec3& forward,
                                   const Vec3& right, const Vec3& up, uint32_t flags, Array<uint8_t>& out_blob)
{
    const HeightFieldCookInput in = {rows, cols, heights, cell_materials, row_spacing, col_spacing, forward, right, up,
                                     flags};
    return cook_heightfield(host, in, out_blob);
}

bool shapes_combine_mass(const MassProperties* props, const RigidTransform3* shape_local, uint32_t count,
                         MassProperties& out)
{
    return combine_mass_properties(props, shape_local, count, out);
}

}  // namespace phys
}  // namespace ages
