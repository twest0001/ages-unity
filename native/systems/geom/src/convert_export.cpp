// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Mesh -> host arrays (DESIGN 4.3): one exported vertex per unique tuple of mesh
// vertex and layer elements.
#include "ops_internal.hpp"
#include "views.hpp"

#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"

namespace ages {
namespace geom {
namespace {

struct ExportPlan {
    bool Normals = false;
    bool Tangents = false;
    bool Colors = false;
    bool BySubmesh = false;
    int32 UVs = 0;

    int32 Width = 1;              // ints per corner tuple
    TArray<int32> Tuples;         // Width per corner, corners in host order
    TArray<int32> Triangles;      // mesh triangle ids in export order
    TArray<int32> CornerVertex;   // exported vertex of each corner
    TArray<int32> VertexCorner;   // a corner holding each exported vertex's tuple
    TArray<ages_geom_submesh> Submeshes;
};

ages_result check_export(const FDynamicMesh3& mesh, const ages_geom_export_desc& d, ExportPlan& plan)
{
    const uint32_t known = AGES_GEOM_EXPORT_NORMALS | AGES_GEOM_EXPORT_TANGENTS | AGES_GEOM_EXPORT_COLORS |
                           AGES_GEOM_EXPORT_BY_MATERIAL | AGES_GEOM_EXPORT_SOURCE_IDS;
    if (d.flags & ~known) return AGES_ERR_INVALID_ARG;
    const FDynamicMeshAttributeSet* attributes = mesh.Attributes();
    plan.Normals = (d.flags & AGES_GEOM_EXPORT_NORMALS) != 0;
    plan.Tangents = (d.flags & AGES_GEOM_EXPORT_TANGENTS) != 0;
    plan.Colors = (d.flags & AGES_GEOM_EXPORT_COLORS) != 0;
    plan.BySubmesh = (d.flags & AGES_GEOM_EXPORT_BY_MATERIAL) != 0;
    if (d.uv_layer_count > AGES_GEOM_MAX_UV_LAYERS) return AGES_ERR_INVALID_ARG;
    plan.UVs = (int32)d.uv_layer_count;

    if (plan.Normals && !(attributes && attributes->NumNormalLayers() >= 1)) return AGES_ERR_STATE;
    if (plan.Tangents && !(attributes && attributes->NumNormalLayers() >= 3)) return AGES_ERR_STATE;
    if (plan.Colors && !(attributes && attributes->HasPrimaryColors())) return AGES_ERR_STATE;
    if (plan.UVs > (attributes ? attributes->NumUVLayers() : 0)) return AGES_ERR_STATE;
    return AGES_OK;
}

void build_plan(const FDynamicMesh3& mesh, bool swap_facing, ExportPlan& plan)
{
    const FDynamicMeshAttributeSet* attributes = mesh.Attributes();
    plan.Triangles.Reserve(mesh.TriangleCount());
    for (int32 tid : mesh.TriangleIndicesItr()) plan.Triangles.Add(tid);

    const FDynamicMeshMaterialAttribute* materials =
        plan.BySubmesh && attributes && attributes->HasMaterialID() ? attributes->GetMaterialID() : nullptr;
    auto material_of = [materials](int32 tid) {
        int32 value = 0;
        if (materials) materials->GetValue(tid, &value);
        return value;
    };
    if (materials) {
        plan.Triangles.StableSort([&](int32 a, int32 b) { return material_of(a) < material_of(b); });
    }
    for (int32 i = 0; i < plan.Triangles.Num(); ++i) {
        const int32 material = material_of(plan.Triangles[i]);
        if (plan.Submeshes.IsEmpty() || plan.Submeshes.Last().material_id != material) {
            plan.Submeshes.Add(ages_geom_submesh{material, (uint32_t)i * 3, 0, 0});
        }
        plan.Submeshes.Last().index_count += 3;
    }

    // The overlays that make up a tuple, in the order they sort by.
    TArray<const FDynamicMeshNormalOverlay*> vectors;
    if (plan.Normals || plan.Tangents) vectors.Add(attributes && attributes->NumNormalLayers() >= 1
                                                       ? attributes->PrimaryNormals()
                                                       : nullptr);
    if (plan.Tangents) {
        vectors.Add(attributes->PrimaryTangents());
        vectors.Add(attributes->PrimaryBiTangents());
    }
    plan.Width = 1 + vectors.Num() + (plan.Colors ? 1 : 0) + plan.UVs;

    const int32 corners = plan.Triangles.Num() * 3;
    plan.Tuples.SetNumUninitialized(corners * plan.Width);
    const int order[3] = {0, swap_facing ? 2 : 1, swap_facing ? 1 : 2};
    for (int32 i = 0; i < plan.Triangles.Num(); ++i) {
        const int32 tid = plan.Triangles[i];
        const FIndex3i tri = mesh.GetTriangle(tid);
        for (int k = 0; k < 3; ++k) {
            const int j = order[k];
            int32* tuple = plan.Tuples.GetData() + (i * 3 + k) * plan.Width;
            *tuple++ = tri[j];
            auto element = [tid, j](const auto* overlay) {
                return overlay && overlay->IsSetTriangle(tid) ? overlay->GetTriangle(tid)[j] : -1;
            };
            for (const FDynamicMeshNormalOverlay* overlay : vectors) *tuple++ = element(overlay);
            if (plan.Colors) *tuple++ = element(attributes->PrimaryColors());
            for (int32 layer = 0; layer < plan.UVs; ++layer) *tuple++ = element(attributes->GetUVLayer(layer));
        }
    }

    TArray<int32> sorted;
    sorted.SetNumUninitialized(corners);
    for (int32 c = 0; c < corners; ++c) sorted[c] = c;
    const int32* tuples = plan.Tuples.GetData();
    const int32 width = plan.Width;
    sorted.Sort([tuples, width](int32 a, int32 b) {
        for (int32 k = 0; k < width; ++k) {
            const int32 x = tuples[a * width + k], y = tuples[b * width + k];
            if (x != y) return x < y;
        }
        return false;
    });
    plan.CornerVertex.SetNumUninitialized(corners);
    for (int32 i = 0; i < corners; ++i) {
        const int32 c = sorted[i];
        if (i == 0 || memcmp(tuples + c * width, tuples + sorted[i - 1] * width, sizeof(int32) * (size_t)width) != 0) {
            plan.VertexCorner.Add(c);
        }
        plan.CornerVertex[c] = plan.VertexCorner.Num() - 1;
    }
}

bool views_hold(const ages_geom_mesh_out& out, const ExportPlan& plan, uint32_t flags)
{
    const uint64_t vertices = (uint64_t)plan.VertexCorner.Num();
    const uint64_t indices = (uint64_t)plan.CornerVertex.Num();
    if (!view_holds(out.positions, vertices, sizeof(ages_vec3)) || !view_holds(out.indices, indices, sizeof(uint32_t)))
        return false;
    if (plan.Normals && !view_holds(out.normals, vertices, sizeof(ages_vec3))) return false;
    if (plan.Tangents && !view_holds(out.tangents, vertices, 4 * sizeof(float))) return false;
    if (plan.Colors && !view_holds(out.colors, vertices, 4 * sizeof(float))) return false;
    for (int32 layer = 0; layer < plan.UVs; ++layer) {
        if (!view_holds(out.uvs[layer], vertices, 2 * sizeof(float))) return false;
    }
    if ((plan.BySubmesh || out.submeshes.data) &&
        !view_holds(out.submeshes, (uint64_t)plan.Submeshes.Num(), sizeof(ages_geom_submesh)))
        return false;
    if (flags & AGES_GEOM_EXPORT_SOURCE_IDS) {
        if (!view_holds(out.source_vertex, vertices, sizeof(int32_t)) ||
            !view_holds(out.source_triangle, indices / 3, sizeof(int32_t)))
            return false;
    }
    return true;
}

void write_plan(const FDynamicMesh3& mesh, const ExportPlan& plan, uint32_t flags, const ages_geom_mesh_out& out)
{
    const FDynamicMeshAttributeSet* attributes = mesh.Attributes();
    for (int32 i = 0; i < plan.VertexCorner.Num(); ++i) {
        const int32* tuple = plan.Tuples.GetData() + plan.VertexCorner[i] * plan.Width;
        const int32 vid = *tuple++;
        const FVector3d p = mesh.GetVertex(vid);
        const float position[3] = {(float)p.X, (float)p.Y, (float)p.Z};
        view_write(out.positions, i, position, sizeof(position));

        if (plan.Normals || plan.Tangents) {
            const int32 normal_el = *tuple++;
            float n[3];
            if (normal_el >= 0) {
                element_values(*attributes->PrimaryNormals(), normal_el, n);
            } else {
                const FVector3d computed = FMeshNormals::ComputeVertexNormal(mesh, vid);
                n[0] = (float)computed.X;
                n[1] = (float)computed.Y;
                n[2] = (float)computed.Z;
            }
            if (plan.Normals) view_write(out.normals, i, n, sizeof(n));
            if (plan.Tangents) {
                const int32 tangent_el = *tuple++, bitangent_el = *tuple++;
                float t[4] = {1, 0, 0, 1};
                float b[3] = {0, 0, 0};
                if (tangent_el >= 0) element_values(*attributes->PrimaryTangents(), tangent_el, t);
                if (bitangent_el >= 0) element_values(*attributes->PrimaryBiTangents(), bitangent_el, b);
                const float side = (n[1] * t[2] - n[2] * t[1]) * b[0] + (n[2] * t[0] - n[0] * t[2]) * b[1] +
                                   (n[0] * t[1] - n[1] * t[0]) * b[2];
                t[3] = side < 0 ? -1.0f : 1.0f;
                view_write(out.tangents, i, t, sizeof(t));
            }
        }
        if (plan.Colors) {
            const int32 el = *tuple++;
            float c[4] = {1, 1, 1, 1};
            if (el >= 0) element_values(*attributes->PrimaryColors(), el, c);
            view_write(out.colors, i, c, sizeof(c));
        }
        for (int32 layer = 0; layer < plan.UVs; ++layer) {
            const int32 el = *tuple++;
            float uv[2] = {0, 0};
            if (el >= 0) element_values(*attributes->GetUVLayer(layer), el, uv);
            view_write(out.uvs[layer], i, uv, sizeof(uv));
        }
        if (flags & AGES_GEOM_EXPORT_SOURCE_IDS) view_write(out.source_vertex, i, &vid, sizeof(vid));
    }
    for (int32 c = 0; c < plan.CornerVertex.Num(); ++c) {
        const uint32_t index = (uint32_t)plan.CornerVertex[c];
        view_write(out.indices, c, &index, sizeof(index));
    }
    if (out.submeshes.data) {
        for (int32 s = 0; s < plan.Submeshes.Num(); ++s)
            view_write(out.submeshes, s, &plan.Submeshes[s], sizeof(ages_geom_submesh));
    }
    if (flags & AGES_GEOM_EXPORT_SOURCE_IDS) {
        for (int32 t = 0; t < plan.Triangles.Num(); ++t)
            view_write(out.source_triangle, t, &plan.Triangles[t], sizeof(int32_t));
    }
}

}  // namespace

namespace api {

ages_result AGES_CALL mesh_export_counts(ages_plugin_ctx* ctx, ages_geom_mesh mesh,
                                         const ages_geom_export_desc* desc, ages_geom_export_counts* out_counts)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    ages_result r = check_struct(desc, AGES_GEOM_EXPORT_DESC_VERSION);
    if (r != AGES_OK) return r;
    r = check_struct(out_counts, AGES_GEOM_EXPORT_COUNTS_VERSION);
    if (r != AGES_OK) return r;
    const MeshObject* object = find_mesh(ctx, mesh);
    if (!object) return AGES_ERR_INVALID_HANDLE;

    ExportPlan plan;
    r = check_export(object->Mesh, *desc, plan);
    if (r != AGES_OK) return r;
    build_plan(object->Mesh, ctx->config.facing == AGES_GEOM_FACING_AB_AC, plan);
    out_counts->vertex_count = (uint64_t)plan.VertexCorner.Num();
    out_counts->index_count = (uint64_t)plan.CornerVertex.Num();
    out_counts->submesh_count = (uint32_t)plan.Submeshes.Num();
    out_counts->_pad0 = 0;
    return AGES_OK;
}

ages_result AGES_CALL mesh_export(ages_plugin_ctx* ctx, ages_geom_mesh mesh, const ages_geom_export_desc* desc,
                                  const ages_geom_mesh_out* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    ages_result r = check_struct(desc, AGES_GEOM_EXPORT_DESC_VERSION);
    if (r != AGES_OK) return r;
    r = check_struct(out, AGES_GEOM_MESH_OUT_VERSION);
    if (r != AGES_OK) return r;
    const MeshObject* object = find_mesh(ctx, mesh);
    if (!object) return AGES_ERR_INVALID_HANDLE;

    ExportPlan plan;
    r = check_export(object->Mesh, *desc, plan);
    if (r != AGES_OK) return r;
    build_plan(object->Mesh, ctx->config.facing == AGES_GEOM_FACING_AB_AC, plan);
    if (!views_hold(*out, plan, desc->flags)) return AGES_ERR_BUFFER_TOO_SMALL;
    write_plan(object->Mesh, plan, desc->flags, *out);
    return AGES_OK;
}

}  // namespace api
}  // namespace geom
}  // namespace ages
