// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Host arrays -> mesh (DESIGN 4.2).
#include "ops_internal.hpp"
#include "views.hpp"

#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Spatial/PointHashGrid3.h"

namespace ages {
namespace geom {
namespace {

// Overlay elements per mesh vertex, so that equal values on one vertex share an
// element and real seams stay split.
struct ElementChains {
    TArray<int32> Head;  // by mesh vertex id; -1 = none
    TArray<int32> Next;  // by element id

    template <class Overlay>
    int32 find_or_add(Overlay& overlay, int32 vertex, const float* value, int32 width)
    {
        while (Head.Num() <= vertex) Head.Add(-1);
        float other[4];
        for (int32 el = Head[vertex]; el >= 0; el = Next[el]) {
            element_values(overlay, el, other);
            if (memcmp(other, value, sizeof(float) * (size_t)width) == 0) return el;
        }
        const int32 el = overlay.AppendElement(value);
        while (Next.Num() <= el) Next.Add(-1);
        Next[el] = Head[vertex];
        Head[vertex] = el;
        return el;
    }
};

struct PositionKey {
    uint32 Bits[3];
};

ages_result check_desc(const ages_geom_mesh_desc& d, uint64_t* out_vertices, uint64_t* out_triangles)
{
    const uint32_t known = AGES_GEOM_IMPORT_NO_WELD | AGES_GEOM_IMPORT_WELD_TOLERANCE | AGES_GEOM_IMPORT_SKIP_DEGENERATE;
    if (d.flags & ~known) return AGES_ERR_INVALID_ARG;
    if (d.index_format != AGES_GEOM_INDEX_U32 && d.index_format != AGES_GEOM_INDEX_U16) return AGES_ERR_INVALID_ARG;
    if (d.uv_layer_count > AGES_GEOM_MAX_UV_LAYERS) return AGES_ERR_INVALID_ARG;
    if ((d.flags & AGES_GEOM_IMPORT_WELD_TOLERANCE) &&
        !((d.flags & AGES_GEOM_IMPORT_NO_WELD) == 0 && d.weld_tolerance >= 0 && FMath::IsFinite(d.weld_tolerance))) {
        return AGES_ERR_INVALID_ARG;
    }

    const uint64_t vertices = d.positions.count;
    const uint64_t indices = d.indices.count;
    if (indices % 3 != 0) return AGES_ERR_INVALID_ARG;
    const uint64_t triangles = indices / 3;
    if (vertices > AGES_GEOM_MAX_VERTICES || triangles > AGES_GEOM_MAX_TRIANGLES) return AGES_GEOM_ERR_TOO_LARGE;

    const uint32_t index_size = d.index_format == AGES_GEOM_INDEX_U16 ? 2u : 4u;
    if (!view_holds(d.positions, vertices, sizeof(ages_vec3)) || !view_holds(d.indices, indices, index_size))
        return AGES_ERR_INVALID_ARG;

    // Optional layers: absent (null data) or one entry per vertex / triangle.
    auto optional = [](const ages_cview& v, uint64_t count, uint32_t size) {
        return !v.data || (v.count == count && v.stride >= size);
    };
    if (!optional(d.normals, vertices, sizeof(ages_vec3)) || !optional(d.tangents, vertices, 4 * sizeof(float)) ||
        !optional(d.colors, vertices, 4 * sizeof(float)) || !optional(d.material_ids, triangles, sizeof(int32_t)) ||
        !optional(d.groups, triangles, sizeof(int32_t))) {
        return AGES_ERR_INVALID_ARG;
    }
    for (uint32_t layer = 0; layer < d.uv_layer_count; ++layer) {
        if (!d.uvs[layer].data || !optional(d.uvs[layer], vertices, 2 * sizeof(float))) return AGES_ERR_INVALID_ARG;
    }
    if (d.tangents.data && !d.normals.data) return AGES_ERR_INVALID_ARG;  // the bitangent needs the normal

    for (uint64_t i = 0; i < vertices; ++i) {
        float p[3];
        view_read(d.positions, i, p, sizeof(p));
        if (!FMath::IsFinite(p[0]) || !FMath::IsFinite(p[1]) || !FMath::IsFinite(p[2])) return AGES_ERR_INVALID_ARG;
    }
    *out_vertices = vertices;
    *out_triangles = triangles;
    return AGES_OK;
}

uint32 read_index(const ages_geom_mesh_desc& d, uint64_t i)
{
    if (d.index_format == AGES_GEOM_INDEX_U16) {
        uint16_t v;
        view_read(d.indices, i, &v, sizeof(v));
        return v;
    }
    uint32_t v;
    view_read(d.indices, i, &v, sizeof(v));
    return v;
}

FVector3d read_position(const ages_geom_mesh_desc& d, uint64_t i)
{
    float p[3];
    view_read(d.positions, i, p, sizeof(p));
    return FVector3d(p[0], p[1], p[2]);
}

// Appends the mesh vertices and returns, for each input vertex, its mesh vertex.
void weld_vertices(const ages_geom_mesh_desc& d, int32 count, FDynamicMesh3& mesh, TArray<int32>& vmap)
{
    vmap.SetNumUninitialized(count);
    if (d.flags & AGES_GEOM_IMPORT_NO_WELD) {
        for (int32 i = 0; i < count; ++i) vmap[i] = mesh.AppendVertex(read_position(d, i));
        return;
    }
    if (d.flags & AGES_GEOM_IMPORT_WELD_TOLERANCE) {
        const double tolerance = d.weld_tolerance;
        TPointHashGrid3<int32, double> grid(FMath::Max(tolerance * 4.0, (double)FMathf::ZeroTolerance), -1);
        for (int32 i = 0; i < count; ++i) {
            const FVector3d p = read_position(d, i);
            const TPair<int32, double> found = grid.FindNearestInRadius(
                p, tolerance, [&](const int32& vid) { return DistanceSquared(mesh.GetVertex(vid), p); });
            if (found.Key >= 0) {
                vmap[i] = found.Key;
            } else {
                vmap[i] = mesh.AppendVertex(p);
                grid.InsertPointUnsafe(vmap[i], p);
            }
        }
        return;
    }
    // Exact: input vertices with bit-identical positions share a mesh vertex,
    // numbered in order of first appearance.
    TArray<PositionKey> keys;
    keys.SetNumUninitialized(count);
    TArray<int32> order;
    order.SetNumUninitialized(count);
    for (int32 i = 0; i < count; ++i) {
        view_read(d.positions, i, keys[i].Bits, sizeof(keys[i].Bits));
        order[i] = i;
    }
    order.Sort([&keys](int32 a, int32 b) {
        for (int k = 0; k < 3; ++k) {
            if (keys[a].Bits[k] != keys[b].Bits[k]) return keys[a].Bits[k] < keys[b].Bits[k];
        }
        return a < b;
    });
    TArray<int32> first;  // first input vertex with the same position
    first.SetNumUninitialized(count);
    for (int32 i = 0, head = 0; i < count; ++i) {
        if (i == 0 || memcmp(keys[order[i]].Bits, keys[order[head]].Bits, sizeof(PositionKey)) != 0) head = i;
        first[order[i]] = order[head];
    }
    for (int32 i = 0; i < count; ++i) {
        vmap[i] = first[i] == i ? mesh.AppendVertex(read_position(d, i)) : vmap[first[i]];
    }
}

ages_result build_mesh(const ages_geom_mesh_desc& d, bool swap_facing, int32 vertices, int32 triangles,
                       FDynamicMesh3& mesh, Exec& exec)
{
    for (uint64_t i = 0, n = (uint64_t)triangles * 3; i < n; ++i) {
        if (read_index(d, i) >= (uint32)vertices) return AGES_ERR_INVALID_ARG;
    }

    const bool normals = d.normals.data != nullptr;
    const bool tangents = d.tangents.data != nullptr;
    const bool colors = d.colors.data != nullptr;
    const bool materials = d.material_ids.data != nullptr;
    const bool groups = d.groups.data != nullptr;
    const int32 uv_count = (int32)d.uv_layer_count;

    TArray<int32> vmap;
    weld_vertices(d, vertices, mesh, vmap);
    if (groups) mesh.EnableTriangleGroups();

    FDynamicMeshAttributeSet* attributes = nullptr;
    if (normals || colors || materials || uv_count > 0) {
        mesh.EnableAttributes();
        attributes = mesh.Attributes();
        attributes->SetNumUVLayers(uv_count);
        attributes->SetNumNormalLayers(normals ? 1 : 0);
        if (tangents) attributes->EnableTangents();
        if (colors) attributes->EnablePrimaryColors();
        if (materials) attributes->EnableMaterialID();
    }
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;

    ElementChains normal_chains, tangent_chains, bitangent_chains, color_chains;
    TArray<ElementChains> uv_chains;
    uv_chains.SetNum(uv_count);

    int64 skipped = 0, split = 0;
    for (int32 t = 0; t < triangles; ++t) {
        if ((t & 4095) == 4095 && exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;

        int32 in[3];
        for (int k = 0; k < 3; ++k) in[k] = (int32)read_index(d, (uint64_t)t * 3 + k);
        if (swap_facing) Swap(in[1], in[2]);
        FIndex3i v(vmap[in[0]], vmap[in[1]], vmap[in[2]]);
        if (v.A == v.B || v.B == v.C || v.C == v.A) {
            if (!(d.flags & AGES_GEOM_IMPORT_SKIP_DEGENERATE)) return AGES_ERR_INVALID_ARG;
            ++skipped;
            continue;
        }
        int32 group = 0;
        if (groups) {
            view_read(d.groups, t, &group, sizeof(group));
            if (group < 0 || group == INT32_MAX) return AGES_ERR_INVALID_ARG;
        }
        int32 tid = mesh.AppendTriangle(v, group);
        if (tid == FDynamicMesh3::NonManifoldID || tid == FDynamicMesh3::DuplicateTriangleID) {
            // As Unreal's converters do: give the triangle its own vertices.
            for (int k = 0; k < 3; ++k) v[k] = mesh.AppendVertex(read_position(d, in[k]));
            tid = mesh.AppendTriangle(v, group);
            ++split;
        }
        if (tid < 0) return AGES_ERR_INTERNAL;
        if (!attributes) continue;

        auto set = [&](auto* overlay, ElementChains& chains, int32 width, auto&& value_of) {
            FIndex3i elements;
            for (int k = 0; k < 3; ++k) {
                float value[4] = {0, 0, 0, 0};
                value_of(in[k], value);
                elements[k] = chains.find_or_add(*overlay, v[k], value, width);
            }
            overlay->SetTriangle(tid, elements);
        };
        auto floats = [](const ages_cview& view, int32 width) {
            return [&view, width](int32 i, float* out) { view_read(view, i, out, sizeof(float) * (size_t)width); };
        };
        if (normals) set(attributes->PrimaryNormals(), normal_chains, 3, floats(d.normals, 3));
        if (tangents) {
            set(attributes->PrimaryTangents(), tangent_chains, 3, floats(d.tangents, 3));
            set(attributes->PrimaryBiTangents(), bitangent_chains, 3, [&d](int32 i, float* out) {
                float n[3], tw[4];
                view_read(d.normals, i, n, sizeof(n));
                view_read(d.tangents, i, tw, sizeof(tw));
                const float w = tw[3] < 0 ? -1.0f : 1.0f;
                out[0] = (n[1] * tw[2] - n[2] * tw[1]) * w;
                out[1] = (n[2] * tw[0] - n[0] * tw[2]) * w;
                out[2] = (n[0] * tw[1] - n[1] * tw[0]) * w;
            });
        }
        if (colors) set(attributes->PrimaryColors(), color_chains, 4, floats(d.colors, 4));
        for (int32 layer = 0; layer < uv_count; ++layer) {
            set(attributes->GetUVLayer(layer), uv_chains[layer], 2, floats(d.uvs[layer], 2));
        }
        if (materials) {
            int32 material;
            view_read(d.material_ids, t, &material, sizeof(material));
            attributes->GetMaterialID()->SetValue(tid, material);
        }
    }

    if (skipped) exec.warn(AGES_GEOM_WARN_DEGENERATE_SKIPPED);
    if (split) exec.warn(AGES_GEOM_WARN_NONMANIFOLD_SPLIT);
    return AGES_OK;
}

}  // namespace

namespace api {

ages_result AGES_CALL mesh_set_arrays(ages_plugin_ctx* ctx, ages_geom_mesh mesh, const ages_geom_mesh_desc* desc,
                                      const ages_geom_exec* c_exec)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();
    ages_result r = check_struct(desc, AGES_GEOM_MESH_DESC_VERSION);
    if (r != AGES_OK) return r;
    MeshObject* object = find_mesh(ctx, mesh);
    if (!object) return AGES_ERR_INVALID_HANDLE;

    uint64_t vertices = 0, triangles = 0;
    r = check_desc(*desc, &vertices, &triangles);
    if (r != AGES_OK) return r;

    MeshEdit edit(ctx, *object);
    r = build_mesh(*desc, ctx->config.facing == AGES_GEOM_FACING_AB_AC, (int32)vertices, (int32)triangles, edit.mesh(),
                   exec);
    if (r != AGES_OK) return r;
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;
    edit.commit();
    return exec.success();
}

}  // namespace api
}  // namespace geom
}  // namespace ages
