// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/DirectedGraphAlgo.h
//           Engine/Source/Runtime/SignalProcessing/Private/DirectedGraphAlgo.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: see graph_algo.cpp.
#ifndef AGES_AG_EPIC_GRAPH_ALGO_HPP
#define AGES_AG_EPIC_GRAPH_ALGO_HPP

#include "ages/core/host.hpp"

namespace ages {
namespace ag {

struct GraphEdge {
    uint32_t from;
    uint32_t to;
};

// Order vertices 0..vertex_count-1 so that every edge points forward, with the
// depth-first sort 5.9 uses to build a graph's execution order. Deterministic;
// vertices with no ordering between them keep their index order where the
// depth-first walk allows. AGES_ERR_CORRUPT_DATA if the edges have a cycle.
ages_result depth_first_topological_sort(const Host& host, uint32_t vertex_count, const GraphEdge* edges,
                                         uint32_t edge_count, uint32_t* out_order);

} // namespace ag
} // namespace ages

#endif
