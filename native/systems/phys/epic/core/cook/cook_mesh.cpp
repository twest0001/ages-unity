// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/TriangleMeshImplicitObject.cpp,
//           TriangleMesh.cpp (edge adjacency)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: a median-split binary BVH built in breadth-first order (so a validator can
// prove it is a tree), and per-edge neighbours over position-welded vertices.

#include "systems/phys/common/dmath64.hpp"
#include "../mesh/mesh_data.hpp"
#include "systems/phys/common/sort.hpp"
#include "blob.hpp"
#include "cook.hpp"

namespace ages {
namespace phys {
namespace {

constexpr uint32_t kLeafSize = 4;
constexpr uint32_t kFlagFlipWinding = 1;      // AGES_PHYS_COOK_FLIP_WINDING
constexpr uint32_t kFlagCullBackfaces = 4;    // AGES_PHYS_COOK_CULL_BACKFACE_QUERIES

struct Edge {
    uint32_t a, b;        // welded vertex ids, a < b
    uint32_t slot;        // triangle * 3 + edge
};

bool finite(const Vec3f& v)
{
    return __builtin_fabsf(v.x) <= 1e8f && __builtin_fabsf(v.y) <= 1e8f && __builtin_fabsf(v.z) <= 1e8f;
}

}  // namespace

ages_result cook_mesh(const ages_host_api* api, const MeshCookInput& in, ages::Array<uint8_t>& out_blob)
{
    if (!api || !in.points || !in.indices || in.point_count < 3 || in.index_count < 3 || in.index_count % 3 != 0 ||
        in.index_count / 3 > 16777216u || in.point_count > 50331648u) {
        return AGES_ERR_INVALID_ARG;
    }
    const Host host(api);
    const uint32_t tris = in.index_count / 3;
    for (uint32_t i = 0; i < in.point_count; ++i) {
        if (!finite(in.points[i])) return AGES_ERR_INVALID_ARG;
    }

    Array<uint32_t> indices(host), order(host), weld(host), sorted(host);
    Array<Vec3f> lo(host), hi(host), centre(host);
    if (!indices.resize(in.index_count) || !order.resize(tris) || !lo.resize(tris) || !hi.resize(tris) ||
        !centre.resize(tris) || !weld.resize(in.point_count) || !sorted.resize(in.point_count)) {
        return AGES_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t t = 0; t < tris; ++t) {
        uint32_t v[3] = {in.indices[3 * t], in.indices[3 * t + 1], in.indices[3 * t + 2]};
        if (v[0] >= in.point_count || v[1] >= in.point_count || v[2] >= in.point_count) return AGES_ERR_INVALID_ARG;
        if (in.flags & kFlagFlipWinding) {
            const uint32_t s = v[1];
            v[1] = v[2];
            v[2] = s;
        }
        AABB3f box = AABB3f::empty_aabb();
        for (int32_t k = 0; k < 3; ++k) {
            indices[3 * t + uint32_t(k)] = v[k];
            box.grow_to_include(in.points[v[k]]);
        }
        order[t] = t;
        lo[t] = box.min;
        hi[t] = box.max;
        centre[t] = (box.min + box.max) * 0.5f;
    }

    // Breadth-first median split along the longest centroid axis.
    Array<MeshNode> nodes(host);
    Array<uint32_t> begin(host), end(host);
    if (!nodes.push(MeshNode{}) || !begin.push(0) || !end.push(tris)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t n = 0; n < nodes.size(); ++n) {
        const uint32_t first = begin[n], last = end[n];
        AABB3f box = AABB3f::empty_aabb(), centres = AABB3f::empty_aabb();
        for (uint32_t i = first; i < last; ++i) {
            box.grow_to_include(lo[order[i]]);
            box.grow_to_include(hi[order[i]]);
            centres.grow_to_include(centre[order[i]]);
        }
        MeshNode node = {};
        node.min = box.min;
        node.max = box.max;
        if (last - first <= kLeafSize) {
            node.first = first;
            node.count = last - first;
        } else {
            const Vec3f e = centres.max - centres.min;
            const int32_t axis = e.x >= e.y && e.x >= e.z ? 0 : (e.y >= e.z ? 1 : 2);
            core::heap_sort(order.data() + first, last - first, [&](uint32_t a, uint32_t b) {
                return centre[a][axis] < centre[b][axis] || (centre[a][axis] == centre[b][axis] && a < b);
            });
            const uint32_t middle = first + (last - first) / 2;
            node.first = nodes.size();
            node.count = 0;
            if (!nodes.push(MeshNode{}) || !begin.push(first) || !end.push(middle) || !nodes.push(MeshNode{}) ||
                !begin.push(middle) || !end.push(last)) {
                return AGES_ERR_OUT_OF_MEMORY;
            }
        }
        nodes[n] = node;
    }

    // Weld equal positions, then pair the triangle edges.
    for (uint32_t i = 0; i < in.point_count; ++i) sorted[i] = i;
    const auto position_less = [&](uint32_t a, uint32_t b) {
        const Vec3f& p = in.points[a];
        const Vec3f& q = in.points[b];
        if (p.x != q.x) return p.x < q.x;
        if (p.y != q.y) return p.y < q.y;
        if (p.z != q.z) return p.z < q.z;
        return a < b;
    };
    core::heap_sort(sorted.data(), in.point_count, position_less);
    for (uint32_t i = 0; i < in.point_count; ++i) {
        const uint32_t v = sorted[i];
        const uint32_t prev = i ? sorted[i - 1] : v;
        const bool same = i && in.points[v].x == in.points[prev].x && in.points[v].y == in.points[prev].y &&
                          in.points[v].z == in.points[prev].z;
        weld[v] = same ? weld[prev] : v;
    }
    Array<Edge> edges(host);
    Array<int32_t> adjacency(host);
    if (!edges.resize(in.index_count) || !adjacency.resize(in.index_count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t s = 0; s < in.index_count; ++s) {
        const uint32_t a = weld[indices[s]];
        const uint32_t b = weld[indices[s - s % 3 + (s % 3 + 1) % 3]];
        edges[s] = Edge{a < b ? a : b, a < b ? b : a, s};
        adjacency[s] = -1;
    }
    core::heap_sort(edges.data(), edges.size(), [](const Edge& x, const Edge& y) {
        return x.a < y.a || (x.a == y.a && (x.b < y.b || (x.b == y.b && x.slot < y.slot)));
    });
    for (uint32_t i = 0; i < edges.size();) {
        uint32_t j = i + 1;
        while (j < edges.size() && edges[j].a == edges[i].a && edges[j].b == edges[i].b) ++j;
        // Only two-triangle edges are smoothed.
        if (j - i == 2 && edges[i].a != edges[i].b) {
            adjacency[edges[i].slot] = int32_t(edges[i + 1].slot / 3);
            adjacency[edges[i + 1].slot] = int32_t(edges[i].slot / 3);
        }
        i = j;
    }

    MeshData data;
    memset(static_cast<void*>(&data), 0, sizeof data);
    data.vertex_count = in.point_count;
    data.triangle_count = tris;
    data.node_count = nodes.size();
    data.flags = (in.point_count >= 65536u ? kMeshWideIndices : 0u) |
                 ((in.flags & kFlagCullBackfaces) ? kMeshCullBackfaces : 0u);
    data.bounds = AABB3::empty_aabb();
    data.bounds.grow_to_include(Vec3(nodes[0].min));
    data.bounds.grow_to_include(Vec3(nodes[0].max));

    core::BlobBuilder blob(out_blob);
    uint32_t root = 0;
    bool ok = blob.begin() && blob.reserve(sizeof data, root);
    ok = ok && blob.section(in.points, uint64_t(in.point_count) * sizeof(Vec3f), data.vertices_offset);
    if (data.flags & kMeshWideIndices) {
        ok = ok && blob.section(indices.data(), uint64_t(in.index_count) * 4, data.indices_offset);
    } else {
        ok = ok && blob.reserve(uint64_t(in.index_count) * 2, data.indices_offset);
        for (uint32_t i = 0; ok && i < in.index_count; ++i) {
            reinterpret_cast<uint16_t*>(blob.at(data.indices_offset))[i] = uint16_t(indices[i]);
        }
    }
    if (in.face_materials) ok = ok && blob.section(in.face_materials, uint64_t(tris) * 2, data.materials_offset);
    ok = ok && blob.section(nodes.data(), uint64_t(nodes.size()) * sizeof(MeshNode), data.nodes_offset);
    ok = ok && blob.section(order.data(), uint64_t(tris) * 4, data.leaf_offset);
    ok = ok && blob.section(adjacency.data(), uint64_t(in.index_count) * 4, data.adjacency_offset);
    if (ok) memcpy(blob.at(root), &data, sizeof data);
    ok = ok && blob.finish(core::kBlobMesh, core::kMeshCookVersion);
    return ok ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

}  // namespace phys
}  // namespace ages
