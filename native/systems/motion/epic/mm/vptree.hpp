// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/PoseSearch/Source/Runtime/Public/PoseSearch/VPTree.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Vantage-point tree over the weighted feature vectors of a database. Distances
// are Euclidean after the weights are applied, so the triangle inequality holds.
#ifndef AGES_MOTION_EPIC_MM_VPTREE_HPP
#define AGES_MOTION_EPIC_MM_VPTREE_HPP

#include <stdint.h>

#include "../../src/mm_blob.hpp"
#include "ages/core/array.hpp"

namespace ages {
namespace motion {
namespace mm {

constexpr uint32_t kVpMaxDepth = 64;

// A tree over poses[0..count), nodes in depth-first order with the root first.
bool vp_build(Host host, const float* values, const float* weights_sqrt, uint32_t dims,
              const uint32_t* poses, uint32_t count, Array<VpNode>* nodes);

// True if the nodes form a tree vp_search can walk, with poses < pose_count.
bool vp_valid(Host host, const VpNode* nodes, uint32_t node_count, uint32_t pose_count);

// The k nearest poses of `query` (unweighted), ascending, in out[0..return).
// Neighbor::index is the pose; distance_sq is the squared weighted distance.
uint32_t vp_search(const VpNode* nodes, uint32_t node_count, const float* values, const float* weights_sqrt,
                   uint32_t dims, const float* query, uint32_t k, Neighbor* out);

}  // namespace mm
}  // namespace motion
}  // namespace ages

#endif
