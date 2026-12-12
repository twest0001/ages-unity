// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/TriangleMeshImplicitObject.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: the vertices, triangles, FTrimeshBVH and material indices of
// FTriangleMeshImplicitObject as one pointer-free block. Triangles keep the host's
// order; the BVH leaves index them through leaf_triangles.
#ifndef AGES_PHYS_CORE_MESH_DATA_HPP
#define AGES_PHYS_CORE_MESH_DATA_HPP

#include "ages/phys/math.hpp"

namespace ages {
namespace phys {

struct MeshNode {
    Vec3f min;
    uint32_t first;     // leaf: first entry of leaf_triangles; inner: first of two adjacent children
    Vec3f max;
    uint32_t count;     // leaf: triangle count; inner: 0
};

constexpr uint32_t kMeshWideIndices = 1;     // 32-bit vertex indices
constexpr uint32_t kMeshCullBackfaces = 2;   // AGES_PHYS_COOK_CULL_BACKFACE_QUERIES

struct MeshData {
    uint32_t vertex_count;
    uint32_t triangle_count;
    uint32_t node_count;
    uint32_t flags;
    uint32_t vertices_offset;        // Vec3f[vertex_count]
    uint32_t indices_offset;         // uint16_t or uint32_t [3 * triangle_count]
    uint32_t materials_offset;       // uint16_t[triangle_count], 0 if none
    uint32_t nodes_offset;           // MeshNode[node_count]; node 0 is the root
    uint32_t leaf_offset;            // uint32_t[triangle_count]
    uint32_t adjacency_offset;       // int32_t[3 * triangle_count], -1 for none
    uint32_t _pad0[2];
    AABB3 bounds;

    const uint8_t* at(uint32_t offset) const { return reinterpret_cast<const uint8_t*>(this) + offset; }
    const Vec3f* vertices() const { return reinterpret_cast<const Vec3f*>(at(vertices_offset)); }
    const MeshNode* nodes() const { return reinterpret_cast<const MeshNode*>(at(nodes_offset)); }
    const uint32_t* leaf_triangles() const { return reinterpret_cast<const uint32_t*>(at(leaf_offset)); }
    const int32_t* adjacency() const { return reinterpret_cast<const int32_t*>(at(adjacency_offset)); }
    const uint16_t* materials() const
    {
        return materials_offset ? reinterpret_cast<const uint16_t*>(at(materials_offset)) : nullptr;
    }
    uint32_t index(uint32_t i) const
    {
        return (flags & kMeshWideIndices) ? reinterpret_cast<const uint32_t*>(at(indices_offset))[i]
                                          : reinterpret_cast<const uint16_t*>(at(indices_offset))[i];
    }
};

}  // namespace phys
}  // namespace ages

#endif
