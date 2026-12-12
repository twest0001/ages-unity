// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/WorldPartition/DataLayer/WorldDataLayers.cpp,
//           Engine/Source/Runtime/Engine/Private/WorldPartition/DataLayer/DataLayerManager.cpp,
//           Engine/Source/Runtime/Engine/Private/WorldPartition/WorldPartitionRuntimeHash.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Layer states: effective state under parents, and a cell's state from its layers.
// Changes: flat arrays indexed by layer in place of named instances; effective
// states are computed in one pass over a parents-first order; no external, client
// only or server only layers.
#ifndef AGES_STREAM_EPIC_LAYER_STATE_HPP
#define AGES_STREAM_EPIC_LAYER_STATE_HPP

#include "ages/ages_stream.h"

namespace ages {
namespace stream {

// effective = min(own, every parent). `order` lists every layer, parents first;
// parents[i] is a layer index or AGES_STREAM_NONE.
void resolve_effective_layers(const uint32_t* order, const uint32_t* parents, const int8_t* requested,
                              uint32_t count, int8_t* out_effective);

// The state a cell's layers allow: no layers = Activated; ANY (default) = the
// highest state any of them has; ALL = the lowest.
int32_t resolve_cell_layer_state(const int8_t* effective, const uint32_t* layers, uint32_t count, bool all_layers);

}  // namespace stream
}  // namespace ages

#endif
