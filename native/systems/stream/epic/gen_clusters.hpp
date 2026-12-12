// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Public/ReferenceCluster.h
//           Engine/Source/Runtime/Engine/Private/ReferenceCluster.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Reference clusters: groups of objects connected by references, in either
// direction. Objects with no references are clusters of one.
//
// Changes from the original:
//  - union-find in index order instead of a depth-first walk over a hash map, so
//    cluster numbers don't depend on hash order: clusters are numbered by their
//    lowest object index;
//  - objects are indices, not ids, and references are (from, to) pairs;
//  - the result is a cluster number per object, not a list per cluster.
#ifndef AGES_STREAM_EPIC_GEN_CLUSTERS_HPP
#define AGES_STREAM_EPIC_GEN_CLUSTERS_HPP

#include "ages/ages_stream.h"
#include "ages/core/host.hpp"

namespace ages {
namespace stream {

// refs: `ref_count` ages_stream_gen_ref, `ref_stride` bytes apart, every index
// below object_count. out_cluster: object_count entries.
// False when out of memory.
bool build_reference_clusters(const Host& host, uint32_t object_count, const void* refs, uint64_t ref_count,
                              uint32_t ref_stride, uint32_t* out_cluster, uint32_t* out_cluster_count);

}  // namespace stream
}  // namespace ages

#endif
