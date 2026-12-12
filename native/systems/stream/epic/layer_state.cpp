// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/WorldPartition/DataLayer/WorldDataLayers.cpp,
//           Engine/Source/Runtime/Engine/Private/WorldPartition/DataLayer/DataLayerManager.cpp,
//           Engine/Source/Runtime/Engine/Private/WorldPartition/WorldPartitionRuntimeHash.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// See layer_state.hpp for the changes.
#include "epic/layer_state.hpp"

namespace ages {
namespace stream {

void resolve_effective_layers(const uint32_t* order, const uint32_t* parents, const int8_t* requested,
                              uint32_t count, int8_t* out_effective)
{
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t layer = order[i];
        int8_t state = requested[layer];
        const uint32_t parent = parents[layer];
        // Apply min logic with the parent, whose own parents are already in it.
        if (parent != AGES_STREAM_NONE && out_effective[parent] < state) state = out_effective[parent];
        out_effective[layer] = state;
    }
}

int32_t resolve_cell_layer_state(const int8_t* effective, const uint32_t* layers, uint32_t count, bool all_layers)
{
    if (count == 0) return AGES_STREAM_ACTIVATED;
    int32_t any = AGES_STREAM_UNLOADED, all = AGES_STREAM_ACTIVATED;
    for (uint32_t i = 0; i < count; ++i) {
        const int32_t s = effective[layers[i]];
        if (s > any) any = s;
        if (s < all) all = s;
    }
    return all_layers ? all : any;
}

}  // namespace stream
}  // namespace ages
