// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/ReferenceCluster.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// See gen_clusters.hpp for the list of changes.
#include "epic/gen_clusters.hpp"

#include <string.h>

#include "ages/core/array.hpp"

namespace ages {
namespace stream {

namespace {

uint32_t find_root(uint32_t* parent, uint32_t i)
{
    while (parent[i] != i) {
        parent[i] = parent[parent[i]];  // path halving
        i = parent[i];
    }
    return i;
}

}  // namespace

bool build_reference_clusters(const Host& host, uint32_t object_count, const void* refs, uint64_t ref_count,
                              uint32_t ref_stride, uint32_t* out_cluster, uint32_t* out_cluster_count)
{
    Array<uint32_t> parent(host, AGES_MEM_TEMP);
    if (!parent.resize(object_count)) return false;
    for (uint32_t i = 0; i < object_count; ++i) parent[i] = i;

    const uint8_t* bytes = static_cast<const uint8_t*>(refs);
    for (uint64_t i = 0; i < ref_count; ++i) {
        ages_stream_gen_ref ref;
        memcpy(&ref, bytes + i * ref_stride, sizeof ref);
        const uint32_t a = find_root(parent.data(), ref.from);
        const uint32_t b = find_root(parent.data(), ref.to);
        // The smaller index stays the root: a root is its cluster's first object.
        if (a < b)
            parent[b] = a;
        else if (b < a)
            parent[a] = b;
    }

    uint32_t count = 0;
    for (uint32_t i = 0; i < object_count; ++i) {
        const uint32_t root = find_root(parent.data(), i);
        out_cluster[i] = root == i ? count++ : out_cluster[root];
    }
    *out_cluster_count = count;
    return true;
}

}  // namespace stream
}  // namespace ages
