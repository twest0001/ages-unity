// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosSpatialPartitions/Public/ChaosSpatialPartitions/ISpatialPartition.h,
//           Collections/DefaultSpatialPartitionCollection.h, Library/DynamicAabbTree.h, Library/StaticAabbTree.h,
//           SpatialClassification.h, SpatialHandle.h, QueryData.h, Visitors.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ages_physcore internal contract (lead-owned): the broadphase and scene-query
// acceleration structure. ADAPT: the 5.9 ChaosSpatialPartitions module (dynamic AABB
// tree + time-sliced static AABB tree behind one collection) with its virtual
// ISpatialPartition interface replaced by this one concrete class, visitors as
// function pointers, and storage on the host allocator. DESIGN section 2.3 explains
// why this replaces Chaos's TAABBTree collection for us.
#ifndef AGES_PHYS_SPATIAL_HPP
#define AGES_PHYS_SPATIAL_HPP

#include "ages/phys/math.hpp"

struct ages_host_api;

namespace ages {
namespace phys {

// FSpatialClassification: which bucket an entry lives in.
enum class SpatialCategory : uint8_t {
    Static = 0,     // static tree, rebuilt time-sliced
    Dynamic = 1,    // dynamic tree, refit/reinserted every update
    QueryOnly = 2,  // query-only shapes (not in simulation pairs)
};
constexpr uint8_t kCategoryMaskAll = 0x7;

// FSpatialHandle: opaque slot of an entry; stored in the body, never saved (rebuilt on load).
struct SpatialHandle {
    uint32_t index = 0xFFFFFFFFu;
    uint8_t category = 0;
    uint8_t _pad0[3] = {0, 0, 0};
};

// Visitor return: keep going or stop the query.
enum class VisitResult : uint8_t { Continue = 0, Stop = 1 };

// user_data is the 64-bit payload given at insert (Track B: body slot + shape index).
struct OverlapVisitor {
    void* user;
    VisitResult (*visit)(void* user, uint64_t user_data, const AABB3& bounds);
};
struct RaycastVisitor {
    void* user;
    // Return Stop, or Continue with *in_out_length shortened to clip the ray (closest-hit queries).
    VisitResult (*visit)(void* user, uint64_t user_data, const AABB3& bounds, Real* in_out_length);
};
struct SweepVisitor {
    void* user;
    VisitResult (*visit)(void* user, uint64_t user_data, const AABB3& bounds, Real* in_out_length);
};

struct SpatialPartitionConfig {
    uint32_t max_leaf_elements = 8;        // AabbTree leaf size
    uint32_t static_rebuild_budget = 0;    // elements per update for the time-sliced static rebuild; 0 = whole rebuild
    Real dynamic_fat_margin = 0;           // inflation of dynamic entries (internal units)
};

class SpatialPartition {
public:
    bool init(const ages_host_api* host, const SpatialPartitionConfig& config);   // MAIN
    void shutdown();

    void insert(uint64_t user_data, const AABB3& bounds, SpatialCategory category, SpatialHandle& out_handle);
    void update(uint64_t user_data, const AABB3& bounds, SpatialCategory category, SpatialHandle& in_out_handle);
    void remove(SpatialHandle& in_out_handle);
    // Advance the time-sliced static rebuild; refit the dynamic tree. MAIN, once per step.
    void tick();

    // READ: concurrent queries are safe (no mutation, no allocation).
    void overlap(const AABB3& bounds, OverlapVisitor& visitor, uint8_t category_mask = kCategoryMaskAll) const;
    void raycast(const Vec3& start, const Vec3& dir, Real length, RaycastVisitor& visitor,
                 uint8_t category_mask = kCategoryMaskAll) const;
    void sweep(const Vec3& start, const Vec3& dir, Real length, const Vec3& half_extents, SweepVisitor& visitor,
               uint8_t category_mask = kCategoryMaskAll) const;

    // Broadphase helper: every (dynamic entry, any entry) bounds overlap pair, each once,
    // ordered by (min user_data, max user_data) so pair order never depends on tree shape.
    // Writes up to capacity; returns the total. MAIN (uses the caller's scratch).
    uint64_t collect_pairs(uint64_t* out_pairs /* 2 per pair */, uint64_t capacity, void* scratch, uint64_t scratch_bytes) const;

private:
    void* impl_ = nullptr;   // Track A: trees on host memory
};

}  // namespace phys
}  // namespace ages

#endif  // AGES_PHYS_SPATIAL_HPP
