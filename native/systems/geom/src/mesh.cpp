// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Mesh edits (copy, append, transform, compact, fill) and read calls.
#include "ops_internal.hpp"

#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshIndexMappings.h"
#include "DynamicMesh/MeshTransforms.h"
#include "DynamicMeshEditor.h"
#include "MeshBoundaryLoops.h"
#include "Selections/MeshConnectedComponents.h"

namespace ages {
namespace geom {

void ensure_attributes(FDynamicMesh3& mesh)
{
    if (mesh.HasAttributes()) return;
    mesh.EnableAttributes();
    mesh.Attributes()->SetNumUVLayers(0);
    mesh.Attributes()->SetNumNormalLayers(0);
}

bool to_transform(const ages_transform& in, FTransformSRT3d& out)
{
    const float v[10] = {in.rot.x, in.rot.y, in.rot.z, in.rot.w, in.pos.x, in.pos.y, in.pos.z,
                         in.scale.x, in.scale.y, in.scale.z};
    for (float f : v) {
        if (!FMath::IsFinite(f)) return false;
    }
    const double x = in.rot.x, y = in.rot.y, z = in.rot.z, w = in.rot.w;
    const double length = FMath::Sqrt(x * x + y * y + z * z + w * w);
    if (!(length > 1e-6)) return false;
    out = FTransformSRT3d(FQuaterniond(x / length, y / length, z / length, w / length),
                          FVector3d(in.pos.x, in.pos.y, in.pos.z), FVector3d(in.scale.x, in.scale.y, in.scale.z));
    return true;
}

namespace {

// The handle lookup shared by the single-mesh calls.
ages_result lookup(const ages_plugin_ctx* ctx, ages_geom_mesh mesh, MeshObject** out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    *out = find_mesh(ctx, mesh);
    return *out ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

int32 boundary_edges(const FDynamicMesh3& mesh)
{
    int32 count = 0;
    for (int32 eid : mesh.EdgeIndicesItr()) count += mesh.IsBoundaryEdge(eid) ? 1 : 0;
    return count;
}

uint32_t attribute_bits(const FDynamicMesh3& mesh)
{
    uint32_t bits = mesh.HasTriangleGroups() ? AGES_GEOM_ATTR_GROUPS : 0;
    if (const FDynamicMeshAttributeSet* a = mesh.Attributes()) {
        if (a->NumNormalLayers() >= 1) bits |= AGES_GEOM_ATTR_NORMALS;
        if (a->NumNormalLayers() >= 3) bits |= AGES_GEOM_ATTR_TANGENTS;
        if (a->HasPrimaryColors()) bits |= AGES_GEOM_ATTR_COLORS;
        if (a->HasMaterialID()) bits |= AGES_GEOM_ATTR_MATERIAL_IDS;
    }
    return bits;
}

}  // namespace

namespace api {

ages_result AGES_CALL mesh_copy(ages_plugin_ctx* ctx, ages_geom_mesh src, ages_geom_mesh dst)
{
    MeshObject *from, *to;
    ages_result r = lookup(ctx, src, &from);
    if (r == AGES_OK) r = lookup(ctx, dst, &to);
    if (r != AGES_OK) return r;
    MeshEdit edit(ctx, *to);
    edit.start_from(from->Mesh);
    edit.commit();
    return AGES_OK;
}

ages_result AGES_CALL mesh_append(ages_plugin_ctx* ctx, ages_geom_mesh dst, ages_geom_mesh src,
                                  const ages_transform* src_to_dst)
{
    MeshObject *from, *to;
    ages_result r = lookup(ctx, dst, &to);
    if (r == AGES_OK) r = lookup(ctx, src, &from);
    if (r != AGES_OK) return r;
    FTransformSRT3d transform = FTransformSRT3d::Identity();
    if (src_to_dst && !to_transform(*src_to_dst, transform)) return AGES_ERR_INVALID_ARG;
    if ((uint64_t)to->Mesh.MaxVertexID() + (uint64_t)from->Mesh.VertexCount() > AGES_GEOM_MAX_VERTICES ||
        (uint64_t)to->Mesh.MaxTriangleID() + (uint64_t)from->Mesh.TriangleCount() > AGES_GEOM_MAX_TRIANGLES) {
        return AGES_GEOM_ERR_TOO_LARGE;
    }

    // A placed copy of the source (also covers dst == src).
    FDynamicMesh3 part(from->Mesh);
    if (src_to_dst) MeshTransforms::ApplyTransform(part, transform, true);

    MeshEdit edit(ctx, *to);
    FDynamicMesh3& mesh = edit.start_from(to->Mesh);
    if (part.HasTriangleGroups() && !mesh.HasTriangleGroups()) mesh.EnableTriangleGroups();
    if (part.HasAttributes()) {
        ensure_attributes(mesh);
        mesh.Attributes()->EnableMatchingAttributes(*part.Attributes(), false, false);
    }
    FDynamicMeshEditor editor(&mesh);
    FMeshIndexMappings mappings;
    editor.AppendMesh(&part, mappings);
    edit.commit();
    return AGES_OK;
}

ages_result AGES_CALL mesh_transform(ages_plugin_ctx* ctx, ages_geom_mesh mesh, const ages_transform* transform)
{
    MeshObject* object;
    const ages_result r = lookup(ctx, mesh, &object);
    if (r != AGES_OK) return r;
    FTransformSRT3d t;
    if (!transform || !to_transform(*transform, t)) return AGES_ERR_INVALID_ARG;
    MeshTransforms::ApplyTransform(object->Mesh, t, true);
    touch(ctx, *object);
    return AGES_OK;
}

ages_result AGES_CALL mesh_compact(ages_plugin_ctx* ctx, ages_geom_mesh mesh)
{
    MeshObject* object;
    const ages_result r = lookup(ctx, mesh, &object);
    if (r != AGES_OK) return r;
    object->Mesh.CompactInPlace();
    touch(ctx, *object);
    return AGES_OK;
}

ages_result AGES_CALL mesh_fill_triangles(ages_plugin_ctx* ctx, ages_geom_mesh mesh, int32_t key, int32_t value)
{
    MeshObject* object;
    const ages_result r = lookup(ctx, mesh, &object);
    if (r != AGES_OK) return r;
    FDynamicMesh3& m = object->Mesh;
    if (key == AGES_GEOM_KEY_MATERIAL) {
        ensure_attributes(m);
        if (!m.Attributes()->HasMaterialID()) m.Attributes()->EnableMaterialID();
        for (int32 tid : m.TriangleIndicesItr()) m.Attributes()->GetMaterialID()->SetValue(tid, value);
    } else if (key == AGES_GEOM_KEY_GROUP) {
        if (value < 0 || value == INT32_MAX) return AGES_ERR_INVALID_ARG;
        if (!m.HasTriangleGroups()) m.EnableTriangleGroups();
        for (int32 tid : m.TriangleIndicesItr()) m.SetTriangleGroup(tid, value);
    } else {
        return AGES_ERR_INVALID_ARG;
    }
    touch(ctx, *object);
    return AGES_OK;
}

ages_result AGES_CALL mesh_info(ages_plugin_ctx* ctx, ages_geom_mesh mesh, ages_geom_mesh_info* out_info)
{
    MeshObject* object;
    ages_result r = lookup(ctx, mesh, &object);
    if (r != AGES_OK) return r;
    r = check_struct(out_info, AGES_GEOM_MESH_INFO_VERSION);
    if (r != AGES_OK) return r;
    const FDynamicMesh3& m = object->Mesh;
    out_info->user = object->User;
    out_info->change_stamp = object->Stamp;
    out_info->vertex_count = m.VertexCount();
    out_info->triangle_count = m.TriangleCount();
    out_info->edge_count = m.EdgeCount();
    out_info->max_vertex_id = m.MaxVertexID();
    out_info->max_triangle_id = m.MaxTriangleID();
    out_info->max_edge_id = m.MaxEdgeID();
    out_info->uv_layer_count = m.HasAttributes() ? (uint32_t)m.Attributes()->NumUVLayers() : 0;
    out_info->attributes = attribute_bits(m);
    out_info->boundary_edge_count = boundary_edges(m);
    out_info->_pad0 = 0;
    out_info->bounds_min = ages_vec3{0, 0, 0};
    out_info->bounds_max = ages_vec3{0, 0, 0};
    if (m.VertexCount() > 0) {
        const FAxisAlignedBox3d box = m.GetBounds();
        out_info->bounds_min = ages_vec3{(float)box.Min.X, (float)box.Min.Y, (float)box.Min.Z};
        out_info->bounds_max = ages_vec3{(float)box.Max.X, (float)box.Max.Y, (float)box.Max.Z};
    }
    return AGES_OK;
}

ages_result AGES_CALL mesh_check(ages_plugin_ctx* ctx, ages_geom_mesh mesh, uint32_t flags,
                                 ages_geom_mesh_check* out_check)
{
    MeshObject* object;
    ages_result r = lookup(ctx, mesh, &object);
    if (r != AGES_OK) return r;
    r = check_struct(out_check, AGES_GEOM_MESH_CHECK_VERSION);
    if (r != AGES_OK) return r;
    if (flags & ~AGES_GEOM_CHECK_SELF_INTERSECTIONS) return AGES_ERR_INVALID_ARG;
    const FDynamicMesh3& m = object->Mesh;

    uint32_t problems = 0;
    int32 bowties = 0, degenerate = 0;
    for (int32 vid : m.VertexIndicesItr()) bowties += m.IsBowtieVertex(vid) ? 1 : 0;
    // Volume by the divergence theorem. The mesh faces along cross(c - a, b - a),
    // so a . (c x b) is positive for an outward-facing closed surface.
    double area = 0, volume = 0;
    for (int32 tid : m.TriangleIndicesItr()) {
        FVector3d a, b, c;
        m.GetTriVertices(tid, a, b, c);
        const double doubled = FVector3d::CrossProduct(c - a, b - a).Length();
        if (!(doubled > 0)) ++degenerate;
        area += 0.5 * doubled;
        volume += FVector3d::DotProduct(a, FVector3d::CrossProduct(c, b)) / 6.0;
    }

    if (boundary_edges(m) > 0) problems |= AGES_GEOM_PROBLEM_OPEN;
    if (bowties) problems |= AGES_GEOM_PROBLEM_BOWTIES;
    if (degenerate) problems |= AGES_GEOM_PROBLEM_DEGENERATE;
    if (!m.CheckValidity(FDynamicMesh3::FValidityOptions(true, true), EValidityCheckFailMode::ReturnOnly))
        problems |= AGES_GEOM_PROBLEM_INVALID;
    if ((flags & AGES_GEOM_CHECK_SELF_INTERSECTIONS) && has_self_intersections(m))
        problems |= AGES_GEOM_PROBLEM_SELF_INTERSECTING;

    FMeshBoundaryLoops loops(&m);
    FMeshConnectedComponents components(&m);
    components.FindConnectedTriangles();

    out_check->problems = problems;
    out_check->boundary_loops = loops.GetLoopCount();
    out_check->components = components.Num();
    out_check->bowtie_vertices = bowties;
    out_check->degenerate_triangles = degenerate;
    out_check->_pad0 = 0;
    out_check->area = area;
    out_check->volume = volume;
    return AGES_OK;
}

}  // namespace api
}  // namespace geom
}  // namespace ages
