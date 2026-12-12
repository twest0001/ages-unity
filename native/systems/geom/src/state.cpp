// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State save/load (DESIGN 7). Meshes are written as their raw storage, so that
// every element id, free list and one-ring order survives a hot swap. The blob
// is untrusted: a loaded mesh is checked in full before anything uses it.
#include <string.h>

#include "ops_internal.hpp"

#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "ages/core/blob.hpp"

namespace ages {
namespace geom {

namespace {

constexpr uint32_t kChunkConfig = AGES_FOURCC('G', 'C', 'F', 'G');
constexpr uint32_t kChunkMeshPool = AGES_FOURCC('G', 'M', 'H', 'P');
constexpr uint32_t kChunkMesh = AGES_FOURCC('G', 'M', 'S', 'H');
constexpr uint32_t kChunkSpatialPool = AGES_FOURCC('G', 'S', 'H', 'P');
constexpr uint32_t kChunkSpatial = AGES_FOURCC('G', 'S', 'P', 'A');
constexpr uint32_t kChunkVersion = 1;

enum MeshBits : uint32_t {
    kAttributes = 1u,
    kVertexNormals = 2u,
    kVertexColors = 4u,
    kVertexUVs = 8u,
    kTriangleGroups = 16u,
    kColorLayer = 32u,
    kMaterialID = 64u,
    kAllBits = 127u,
};

constexpr uint32_t kMaxGroupLayers = 16;

/* ---- the two archives ----------------------------------------------------- */

struct Saver {
    static constexpr bool kLoading = false;
    ages::BlobWriter& w;

    bool ok() const { return w.ok(); }
    template <class T>
    void pod(T& v)
    {
        w.write(&v, sizeof(T));
    }
    template <class T>
    void vec(TDynamicVector<T>& v)
    {
        uint32_t n = static_cast<uint32_t>(v.Num());
        pod(n);
        for (uint32_t i = 0; i < n && w.ok(); ++i) w.write(&v[i], sizeof(T));
    }
};

struct Loader {
    static constexpr bool kLoading = true;
    ages::BlobReader& r;
    ages_result result = AGES_OK;

    bool ok() const { return result == AGES_OK; }
    void fail(ages_result code = AGES_ERR_CORRUPT_DATA)
    {
        if (ok()) result = code;
    }
    template <class T>
    void pod(T& v)
    {
        if (ok() && r.read(&v, sizeof(T)) != AGES_OK) fail();
    }
    // The count is checked against the chunk before anything is allocated.
    template <class T>
    void vec(TDynamicVector<T>& v)
    {
        uint32_t n = 0;
        pod(n);
        if (!ok()) return;
        if (static_cast<uint64_t>(n) * sizeof(T) > r.remaining()) return fail();
        v.Resize(n);
        for (uint32_t i = 0; i < n && ok(); ++i) {
            if (r.read(&v[i], sizeof(T)) != AGES_OK) fail();
        }
    }
};

}  // namespace

/* ---- access to the containers' storage ------------------------------------ */
// Named as a friend by the ported containers (// AGES: state save/load).
struct StateAccess {
    template <class Ar>
    static void refcounts(Ar& ar, FRefCountVector& rc)
    {
        ar.vec(rc.RefCounts);
        ar.vec(rc.FreeIndices);
        int32 used = rc.UsedCount;
        ar.pod(used);
        rc.UsedCount = used;
    }

    template <class Ar, class Overlay>
    static void overlay(Ar& ar, Overlay& o)
    {
        refcounts(ar, o.ElementsRefCounts);
        ar.vec(o.Elements);
        ar.vec(o.ParentVertices);
        ar.vec(o.ElementTriangles);
    }

    // One mesh, in either direction. On load, `m` is a new mesh.
    template <class Ar>
    static void mesh(Ar& ar, FDynamicMesh3& m)
    {
        uint32_t bits = 0, uv_layers = 0, normal_layers = 0, group_layers = 0;
        int32 group_counter = m.GroupIDCounter;
        if (!Ar::kLoading) {
            FDynamicMeshAttributeSet* a = m.Attributes();
            bits = (a ? kAttributes : 0u) | (m.HasVertexNormals() ? kVertexNormals : 0u) |
                   (m.HasVertexColors() ? kVertexColors : 0u) | (m.HasVertexUVs() ? kVertexUVs : 0u) |
                   (m.HasTriangleGroups() ? kTriangleGroups : 0u);
            if (a) {
                bits |= (a->HasPrimaryColors() ? kColorLayer : 0u) | (a->HasMaterialID() ? kMaterialID : 0u);
                uv_layers = static_cast<uint32_t>(a->NumUVLayers());
                normal_layers = static_cast<uint32_t>(a->NumNormalLayers());
                group_layers = static_cast<uint32_t>(a->NumPolygroupLayers());
            }
        }
        ar.pod(bits);
        ar.pod(uv_layers);
        ar.pod(normal_layers);
        ar.pod(group_layers);
        ar.pod(group_counter);

        if constexpr (Ar::kLoading) {
            if (!ar.ok()) return;
            const bool attributes = (bits & kAttributes) != 0;
            if ((bits & ~kAllBits) || uv_layers > AGES_GEOM_MAX_UV_LAYERS ||
                (normal_layers != 0 && normal_layers != 1 && normal_layers != 3) || group_layers > kMaxGroupLayers ||
                (!attributes && (uv_layers || normal_layers || group_layers || (bits & (kColorLayer | kMaterialID)))) ||
                group_counter < 0) {
                return ar.fail();
            }
            if (bits & kVertexNormals) m.EnableVertexNormals(FVector3f::UnitZ());
            if (bits & kVertexColors) m.EnableVertexColors(FVector3f::Zero());
            if (bits & kVertexUVs) m.EnableVertexUVs(FVector2f::Zero());
            if (bits & kTriangleGroups) m.EnableTriangleGroups();
            m.GroupIDCounter = group_counter;
        }

        refcounts(ar, m.VertexRefCounts);
        ar.vec(m.Vertices);
        if (bits & kVertexNormals) ar.vec(m.VertexNormals.GetValue());
        if (bits & kVertexColors) ar.vec(m.VertexColors.GetValue());
        if (bits & kVertexUVs) ar.vec(m.VertexUVs.GetValue());

        refcounts(ar, m.TriangleRefCounts);
        ar.vec(m.Triangles);
        ar.vec(m.TriangleEdges);
        if (bits & kTriangleGroups) ar.vec(m.TriangleGroups.GetValue());

        refcounts(ar, m.EdgeRefCounts);
        ar.vec(m.Edges);

        FSmallListSet& lists = m.VertexEdgeLists;
        ar.vec(lists.ListHeads);
        ar.vec(lists.ListBlocks);
        ar.vec(lists.FreeBlocks);
        ar.vec(lists.LinkedListElements);
        ar.pod(lists.AllocatedCount);
        ar.pod(lists.FreeHeadIndex);

        if (!(bits & kAttributes)) return;
        if constexpr (Ar::kLoading) {
            if (!ar.ok()) return;
            ensure_attributes(m);
            FDynamicMeshAttributeSet* a = m.Attributes();
            a->SetNumUVLayers(static_cast<int>(uv_layers));
            a->SetNumNormalLayers(static_cast<int>(normal_layers));
            a->SetNumPolygroupLayers(static_cast<int32>(group_layers));
            if (bits & kColorLayer) a->EnablePrimaryColors();
            if (bits & kMaterialID) a->EnableMaterialID();
        }
        FDynamicMeshAttributeSet& a = *m.Attributes();
        for (uint32_t i = 0; i < uv_layers; ++i) overlay(ar, a.UVLayers[i]);
        for (uint32_t i = 0; i < normal_layers; ++i) overlay(ar, a.NormalLayers[i]);
        if (bits & kColorLayer) overlay(ar, *a.ColorLayer);
        if (bits & kMaterialID) ar.vec(a.MaterialIDAttrib->AttribValues);
        for (uint32_t i = 0; i < group_layers; ++i) ar.vec(a.PolygroupLayers[i].AttribValues);
    }

    /* ---- validation of a loaded mesh -------------------------------------- */

    // Live slots hold a count, dead ones do not; the free list names only dead
    // slots, each once.
    static bool valid_refcounts(const FRefCountVector& rc)
    {
        const int32 n = static_cast<int32>(rc.RefCounts.Num());
        TArray<uint8> seen;
        seen.SetNumZeroed(n);
        int32 live = 0;
        for (int32 i = 0; i < n; ++i) live += rc.IsValidUnsafe(i) ? 1 : 0;
        if (live != rc.UsedCount) return false;
        for (int32 i = 0, count = static_cast<int32>(rc.FreeIndices.Num()); i < count; ++i) {
            const int32 f = rc.FreeIndices[i];
            if (f == INDEX_NONE) continue;
            if (f < 0 || f >= n || seen[f] || rc.IsValidUnsafe(f)) return false;
            seen[f] = 1;
        }
        return true;
    }

    // Blocks and linked nodes are in range and used at most once, so every walk
    // ends and no later insert can alias a list.
    static bool valid_lists(const FSmallListSet& s)
    {
        constexpr int32 kBlock = FSmallListSet::BLOCKSIZE + 2;
        constexpr int32 kLink = FSmallListSet::BLOCK_LIST_OFFSET;
        const int32 blocks = static_cast<int32>(s.ListBlocks.Num());
        const int32 nodes = static_cast<int32>(s.LinkedListElements.Num());
        if (blocks % kBlock != 0 || nodes % 2 != 0 || s.AllocatedCount != blocks / kBlock) return false;
        TArray<uint8> used_block, used_node;
        used_block.SetNumZeroed(blocks / kBlock);
        used_node.SetNumZeroed(nodes / 2);

        const auto claim_block = [&](int32 p) {
            if (p < 0 || p >= blocks || p % kBlock != 0 || used_block[p / kBlock]) return false;
            used_block[p / kBlock] = 1;
            return true;
        };
        const auto claim_node = [&](int32 p) {
            if (p < 0 || p >= nodes || p % 2 != 0 || used_node[p / 2]) return false;
            used_node[p / 2] = 1;
            return true;
        };

        for (int32 i = 0, n = static_cast<int32>(s.ListHeads.Num()); i < n; ++i) {
            const int32 head = s.ListHeads[i];
            if (head == FSmallListSet::NullValue) continue;
            if (!claim_block(head)) return false;
            const int32 count = s.ListBlocks[head];
            if (count < 0) return false;
            int32 node = s.ListBlocks[head + kLink];
            for (int32 k = FSmallListSet::BLOCKSIZE; k < count; ++k) {
                if (!claim_node(node)) return false;
                node = s.LinkedListElements[node + 1];
            }
            if (node != FSmallListSet::NullValue) return false;
        }
        for (int32 i = 0, n = static_cast<int32>(s.FreeBlocks.Num()); i < n; ++i) {
            const int32 p = s.FreeBlocks[i];
            if (!claim_block(p) || s.ListBlocks[p + kLink] != FSmallListSet::NullValue) return false;
        }
        for (int32 node = s.FreeHeadIndex; node != FSmallListSet::NullValue; node = s.LinkedListElements[node + 1]) {
            if (!claim_node(node)) return false;
        }
        return true;
    }

    template <class Overlay>
    static bool valid_overlay(const FDynamicMesh3& m, const Overlay& o, int32 element_size)
    {
        const int32 triangles = m.MaxTriangleID();
        const int32 elements = static_cast<int32>(o.ElementsRefCounts.RefCounts.Num());
        if (!valid_refcounts(o.ElementsRefCounts)) return false;
        if (static_cast<int64>(o.Elements.Num()) != static_cast<int64>(elements) * element_size ||
            static_cast<int32>(o.ParentVertices.Num()) != elements ||
            static_cast<int64>(o.ElementTriangles.Num()) != 3 * static_cast<int64>(triangles)) {
            return false;
        }
        for (int32 i = 0, n = static_cast<int32>(o.ElementTriangles.Num()); i < n; ++i) {
            const int32 e = o.ElementTriangles[i];
            if (e < -1 || e >= elements) return false;
        }
        TArray<int32> uses;
        uses.SetNumZeroed(elements);
        for (int32 t = 0; t < triangles; ++t) {
            if (!m.IsTriangle(t)) continue;
            const int32 e0 = o.ElementTriangles[3 * t], e1 = o.ElementTriangles[3 * t + 1],
                        e2 = o.ElementTriangles[3 * t + 2];
            if (e0 == -1 && e1 == -1 && e2 == -1) continue;
            if (e0 == e1 || e0 == e2 || e1 == e2) return false;
            const FIndex3i tri = m.Triangles[t];
            const int32 e[3] = {e0, e1, e2};
            for (int32 j = 0; j < 3; ++j) {
                if (e[j] < 0 || !o.ElementsRefCounts.IsValid(e[j]) || o.ParentVertices[e[j]] != tri[j]) return false;
                ++uses[e[j]];
            }
        }
        for (int32 e = 0; e < elements; ++e) {
            if (!o.ElementsRefCounts.IsValid(e)) continue;
            const int32 parent = o.ParentVertices[e];
            if (parent < -1 || parent >= m.MaxVertexID()) return false;
            if (o.ElementsRefCounts.RefCounts[e] != uses[e] + 1) return false;
            if (uses[e] == 0 && parent >= 0 && m.IsVertex(parent)) return false;
        }
        return true;
    }

    static bool valid_mesh(const FDynamicMesh3& m)
    {
        if (!valid_refcounts(m.VertexRefCounts) || !valid_refcounts(m.TriangleRefCounts) ||
            !valid_refcounts(m.EdgeRefCounts) || !valid_lists(m.VertexEdgeLists)) {
            return false;
        }
        const int32 vertices = m.MaxVertexID(), triangles = m.MaxTriangleID(), edges = m.MaxEdgeID();
        if (static_cast<int32>(m.Vertices.Num()) != vertices || static_cast<int32>(m.Triangles.Num()) != triangles ||
            static_cast<int32>(m.TriangleEdges.Num()) != triangles || static_cast<int32>(m.Edges.Num()) != edges) {
            return false;
        }
        if (m.HasVertexNormals() && static_cast<int32>(m.VertexNormals->Num()) < vertices) return false;
        if (m.HasVertexColors() && static_cast<int32>(m.VertexColors->Num()) < vertices) return false;
        if (m.HasVertexUVs() && static_cast<int32>(m.VertexUVs->Num()) < vertices) return false;
        if (m.HasTriangleGroups() && static_cast<int32>(m.TriangleGroups->Num()) != triangles) return false;
        // Without a free list, there are no free slots.
        if (m.VertexRefCounts.FreeIndices.Num() == 0 && m.VertexRefCounts.UsedCount != vertices) return false;
        if (m.TriangleRefCounts.FreeIndices.Num() == 0 && m.TriangleRefCounts.UsedCount != triangles) return false;

        TArray<int32> triangle_uses, valence;
        triangle_uses.SetNumZeroed(vertices);
        valence.SetNumZeroed(vertices);
        for (int32 e = 0; e < edges; ++e) {
            if (!m.IsEdge(e)) continue;
            const FIndex2i v = m.Edges[e].Vert, t = m.Edges[e].Tri;
            if (m.EdgeRefCounts.RefCounts[e] != 1 || v.A >= v.B || !m.IsVertex(v.A) || !m.IsVertex(v.B)) return false;
            if (!m.IsTriangle(t.A) || (t.B != FDynamicMesh3::InvalidID && (t.B == t.A || !m.IsTriangle(t.B)))) {
                return false;
            }
            if (!m.TriangleEdges[t.A].Contains(e)) return false;
            if (t.B != FDynamicMesh3::InvalidID && !m.TriangleEdges[t.B].Contains(e)) return false;
            ++valence[v.A];
            ++valence[v.B];
        }
        for (int32 t = 0; t < triangles; ++t) {
            if (!m.IsTriangle(t)) continue;
            const FIndex3i v = m.Triangles[t], te = m.TriangleEdges[t];
            if (m.TriangleRefCounts.RefCounts[t] != 1 || v.A == v.B || v.B == v.C || v.C == v.A) return false;
            for (int32 j = 0; j < 3; ++j) {
                if (!m.IsVertex(v[j]) || !m.IsEdge(te[j])) return false;
                ++triangle_uses[v[j]];
                const int32 a = v[j], b = v[(j + 1) % 3];
                const FIndex2i ev = m.Edges[te[j]].Vert;
                if (ev.A != FMath::Min(a, b) || ev.B != FMath::Max(a, b)) return false;
                const FIndex2i et = m.Edges[te[j]].Tri;
                if (et.A != t && et.B != t) return false;
                // The neighbour across the edge runs along it the other way.
                const int32 other = et.A == t ? et.B : et.A;
                if (other != FDynamicMesh3::InvalidID) {
                    const FIndex3i o = m.Triangles[other];
                    if (!((o.A == b && o.B == a) || (o.B == b && o.C == a) || (o.C == b && o.A == a))) return false;
                }
            }
            if (m.HasTriangleGroups()) {
                const int32 group = (*m.TriangleGroups)[t];
                if (group < 0 || group >= m.GroupIDCounter) return false;
            }
        }

        // Each vertex lists exactly its edges, and no two reach the same neighbour.
        const FSmallListSet& lists = m.VertexEdgeLists;
        const int32 heads = static_cast<int32>(lists.ListHeads.Num());
        for (int32 v = vertices; v < heads; ++v) {
            if (lists.ListHeads[v] != FSmallListSet::NullValue) return false;
        }
        TArray<int32> seen_edge, seen_neighbour;
        seen_edge.Init(-1, edges);
        seen_neighbour.Init(-1, vertices);
        for (int32 v = 0; v < vertices; ++v) {
            if (!m.IsVertex(v)) {
                if (v < heads && lists.ListHeads[v] != FSmallListSet::NullValue) return false;
                continue;
            }
            const FVector3d p = m.Vertices[v];
            if (v >= heads || !FMath::IsFinite(p.SquaredLength())) return false;  // also NaN
            if (m.VertexRefCounts.RefCounts[v] != triangle_uses[v] + 1) return false;
            int32 count = 0;
            bool good = true;
            for (int32 e : lists.Values(v)) {
                if (!m.IsEdge(e) || seen_edge[e] == v || !m.Edges[e].Vert.Contains(v)) {
                    good = false;
                    break;
                }
                seen_edge[e] = v;
                const int32 other = m.Edges[e].Vert.A == v ? m.Edges[e].Vert.B : m.Edges[e].Vert.A;
                if (seen_neighbour[other] == v) {
                    good = false;
                    break;
                }
                seen_neighbour[other] = v;
                ++count;
            }
            if (!good || count != valence[v]) return false;
        }

        const FDynamicMeshAttributeSet* a = m.Attributes();
        if (!a) return true;
        for (int32 i = 0; i < a->NumUVLayers(); ++i) {
            if (!valid_overlay(m, a->UVLayers[i], 2)) return false;
        }
        for (int32 i = 0; i < a->NumNormalLayers(); ++i) {
            if (!valid_overlay(m, a->NormalLayers[i], 3)) return false;
        }
        if (a->HasPrimaryColors() && !valid_overlay(m, *a->ColorLayer, 4)) return false;
        if (a->HasMaterialID() && static_cast<int32>(a->MaterialIDAttrib->AttribValues.Num()) < triangles) return false;
        for (int32 i = 0; i < a->NumPolygroupLayers(); ++i) {
            if (static_cast<int32>(a->PolygroupLayers[i].AttribValues.Num()) < triangles) return false;
        }
        return true;
    }
};

namespace {

// Moves to the next chunk with this tag, skipping optional unknown ones.
bool next_chunk(ages::BlobReader& r, uint32_t tag)
{
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        if (chunk.tag == tag) return chunk.version == kChunkVersion;
        if (chunk.flags & AGES_CHUNK_REQUIRED) return false;
    }
    return false;
}

ages_result load_chunks(ages_plugin_ctx* ctx, ages::BlobReader& r)
{
    Loader ar{r};

    if (!next_chunk(r, kChunkConfig)) return AGES_ERR_CORRUPT_DATA;
    int32_t facing = 0, uv_origin = 0;
    uint32_t flags = 0, pad = 0;
    ar.pod(facing);
    ar.pod(uv_origin);
    ar.pod(flags);
    ar.pod(pad);
    if (!ar.ok() || (facing != AGES_GEOM_FACING_AB_AC && facing != AGES_GEOM_FACING_AC_AB) ||
        (uv_origin != AGES_GEOM_UV_ORIGIN_BOTTOM_LEFT && uv_origin != AGES_GEOM_UV_ORIGIN_TOP_LEFT) || flags != 0 ||
        pad != 0) {
        return AGES_ERR_CORRUPT_DATA;
    }

    if (!next_chunk(r, kChunkMeshPool)) return AGES_ERR_CORRUPT_DATA;
    ages_result res = ctx->mesh_ids.load(r);
    if (res != AGES_OK) return res;
    uint64_t next_stamp = 0;
    ar.pod(next_stamp);
    if (!ar.ok() || next_stamp == 0) return AGES_ERR_CORRUPT_DATA;
    ctx->meshes.SetNumZeroed(static_cast<int32>(ctx->mesh_ids.slot_count()));

    for (uint32_t i = 0; i < ctx->mesh_ids.size(); ++i) {
        if (!next_chunk(r, kChunkMesh)) return AGES_ERR_CORRUPT_DATA;
        uint64_t id = 0;
        MeshObject* object = ctx->host.create<MeshObject>();
        if (!object) return AGES_ERR_OUT_OF_MEMORY;
        ctx->meshes[static_cast<int32>(ctx->mesh_ids.index_at(i))] = object;  // freed by clear_objects
        ar.pod(id);
        ar.pod(object->User);
        ar.pod(object->Stamp);
        if (!ar.ok() || id != ctx->mesh_ids.id_at(i) || object->Stamp == 0 || object->Stamp >= next_stamp) {
            return AGES_ERR_CORRUPT_DATA;
        }
        StateAccess::mesh(ar, object->Mesh);
        if (!ar.ok()) return ar.result;
        if (r.remaining() != 0 || !StateAccess::valid_mesh(object->Mesh)) return AGES_ERR_CORRUPT_DATA;
    }

    if (!next_chunk(r, kChunkSpatialPool)) return AGES_ERR_CORRUPT_DATA;
    res = ctx->spatial_ids.load(r);
    if (res != AGES_OK) return res;
    ctx->spatials.SetNumZeroed(static_cast<int32>(ctx->spatial_ids.slot_count()));

    for (uint32_t i = 0; i < ctx->spatial_ids.size(); ++i) {
        if (!next_chunk(r, kChunkSpatial)) return AGES_ERR_CORRUPT_DATA;
        uint64_t id = 0, built = 0;
        ages_geom_mesh mesh = {};
        uint32_t spatial_flags = 0;
        ar.pod(id);
        ar.pod(mesh.id);
        ar.pod(built);
        ar.pod(spatial_flags);
        ar.pod(pad);
        MeshObject* object = ar.ok() ? find_mesh(ctx, mesh) : nullptr;
        if (!object || id != ctx->spatial_ids.id_at(i) || (spatial_flags & ~AGES_GEOM_SPATIAL_WINDING) || pad != 0 ||
            built >= next_stamp) {
            return AGES_ERR_CORRUPT_DATA;
        }
        SpatialObject* spatial = create_spatial_object(ctx->host, mesh, spatial_flags);
        if (!spatial) return AGES_ERR_OUT_OF_MEMORY;
        ctx->spatials[static_cast<int32>(ctx->spatial_ids.index_at(i))] = spatial;
        ++object->SpatialRefs;
        // Trees are not saved: current ones are rebuilt, stale ones stay stale.
        if (built == object->Stamp) {
            build_spatial(*spatial, *object);
        } else {
            set_spatial_built_stamp(*spatial, built);
        }
    }

    ages_state_chunk extra;
    while (r.next_chunk(&extra)) {
        if (extra.flags & AGES_CHUNK_REQUIRED) return AGES_ERR_CORRUPT_DATA;
    }

    ctx->config.facing = facing;
    ctx->config.uv_origin = uv_origin;
    ctx->next_stamp = next_stamp;
    return AGES_OK;
}

}  // namespace

uint64_t state_bytes_estimate(const ages_plugin_ctx* ctx)
{
    uint64_t bytes = 256 + ctx->mesh_ids.slot_count() * 9ull + ctx->spatial_ids.slot_count() * 9ull +
                     ctx->spatial_ids.size() * 48ull;
    for (const MeshObject* object : ctx->meshes) {
        if (!object) continue;
        const FDynamicMesh3& m = object->Mesh;
        // Positions and one-ring lists per vertex; indices and adjacency per
        // triangle and edge; elements and indices per overlay.
        bytes += 256 + static_cast<uint64_t>(m.MaxVertexID()) * 70 + static_cast<uint64_t>(m.MaxTriangleID()) * 34 +
                 static_cast<uint64_t>(m.MaxEdgeID()) * 20;
        if (const FDynamicMeshAttributeSet* a = m.Attributes()) {
            const int32 overlays = a->NumUVLayers() + a->NumNormalLayers() + (a->HasPrimaryColors() ? 1 : 0);
            bytes += static_cast<uint64_t>(m.MaxTriangleID()) * (12ull * overlays + 4) +
                     static_cast<uint64_t>(m.MaxVertexID()) * 18ull * overlays;
        }
    }
    return bytes;
}

namespace api {

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    ages::BlobWriter w(ctx->host, "geom", AGES_GEOM_STATE_SCHEMA);
    Saver ar{w};

    w.begin_chunk(kChunkConfig, kChunkVersion, AGES_CHUNK_REQUIRED);
    w.put(ctx->config.facing);
    w.put(ctx->config.uv_origin);
    w.put(ctx->config.flags);
    w.put(uint32_t(0));
    w.end_chunk();

    w.begin_chunk(kChunkMeshPool, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->mesh_ids.save(w);
    w.put(ctx->next_stamp);
    w.end_chunk();

    for (uint32_t i = 0; i < ctx->mesh_ids.size() && w.ok(); ++i) {
        MeshObject* object = ctx->meshes[static_cast<int32>(ctx->mesh_ids.index_at(i))];
        w.begin_chunk(kChunkMesh, kChunkVersion, AGES_CHUNK_REQUIRED);
        w.put(ctx->mesh_ids.id_at(i));
        w.put(object->User);
        w.put(object->Stamp);
        StateAccess::mesh(ar, object->Mesh);
        w.end_chunk();
    }

    w.begin_chunk(kChunkSpatialPool, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->spatial_ids.save(w);
    w.end_chunk();

    for (uint32_t i = 0; i < ctx->spatial_ids.size() && w.ok(); ++i) {
        const SpatialObject* spatial = ctx->spatials[static_cast<int32>(ctx->spatial_ids.index_at(i))];
        w.begin_chunk(kChunkSpatial, kChunkVersion, AGES_CHUNK_REQUIRED);
        w.put(ctx->spatial_ids.id_at(i));
        w.put(spatial_object_mesh(spatial).id);
        w.put(spatial_object_built_stamp(spatial));
        w.put(spatial_object_flags(spatial));
        w.put(uint32_t(0));
        w.end_chunk();
    }
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->mesh_ids.size() != 0 || ctx->spatial_ids.size() != 0) return AGES_ERR_STATE;
    ages::BlobReader r;
    const ages_result opened = r.open(blob, blob_size, "geom");
    if (opened != AGES_OK) return opened;
    if (r.schema() != AGES_GEOM_STATE_SCHEMA) return AGES_ERR_VERSION;
    clear_objects(ctx);
    const ages_result res = load_chunks(ctx, r);
    if (res != AGES_OK) clear_objects(ctx);  // leave the context valid and empty
    return res;
}

}  // namespace api

}  // namespace geom
}  // namespace ages
