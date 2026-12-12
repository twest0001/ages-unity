// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Private/DirectedGraphAlgo.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0 (only DepthFirstTopologicalSort is ported):
//  - TMap/TArray -> index arrays in host memory; vertices are 0..n-1.
//  - The recursive visit uses an explicit stack (graphs may hold 65535 nodes).
//  - Vertices are visited from the highest index down and children in descending
//    order, so that after the final reverse, unrelated vertices are in index order.
#include "epic/graph/graph_algo.hpp"

#include "ages/core/array.hpp"

namespace ages {
namespace ag {

ages_result depth_first_topological_sort(const Host& host, uint32_t vertex_count, const GraphEdge* edges,
                                         uint32_t edge_count, uint32_t* out_order)
{
    if (!vertex_count) return edge_count ? AGES_ERR_CORRUPT_DATA : AGES_OK;

    Array<uint32_t> begin(host), cursor(host), by_to(host), children(host), stack(host);
    Array<uint8_t> mark(host); // 0 new, 1 temporary (on the stack), 2 permanent
    if (!begin.resize(vertex_count + 1) || !cursor.resize(vertex_count + 1) || !by_to.resize(edge_count) ||
        !children.resize(edge_count) || !stack.reserve(vertex_count) || !mark.resize(vertex_count))
        return AGES_ERR_OUT_OF_MEMORY;

    // Children of every vertex, descending: counting sort by `to` (descending), then
    // a stable counting sort by `from`.
    for (uint32_t i = 0; i < edge_count; ++i) {
        if (edges[i].from >= vertex_count || edges[i].to >= vertex_count) return AGES_ERR_CORRUPT_DATA;
        ++cursor[edges[i].to];
    }
    uint32_t at = 0;
    for (uint32_t v = vertex_count; v-- > 0;) {
        const uint32_t n = cursor[v];
        cursor[v] = at;
        at += n;
    }
    for (uint32_t i = 0; i < edge_count; ++i) by_to[cursor[edges[i].to]++] = i;
    for (uint32_t i = 0; i < edge_count; ++i) ++begin[edges[i].from + 1];
    for (uint32_t v = 0; v < vertex_count; ++v) begin[v + 1] += begin[v];
    for (uint32_t v = 0; v <= vertex_count; ++v) cursor[v] = begin[v];
    for (uint32_t k = 0; k < edge_count; ++k) {
        const GraphEdge& e = edges[by_to[k]];
        children[cursor[e.from]++] = e.to;
    }

    // cursor[v] is now the next child of v to visit.
    for (uint32_t v = 0; v <= vertex_count; ++v) cursor[v] = begin[v];
    uint32_t done = 0;
    for (uint32_t outer = vertex_count; outer-- > 0;) {
        if (mark[outer]) continue;
        mark[outer] = 1;
        stack.clear();
        stack.push(outer);
        while (!stack.empty()) {
            const uint32_t v = stack.back();
            if (cursor[v] < begin[v + 1]) {
                const uint32_t child = children[cursor[v]++];
                if (mark[child] == 2) continue;
                if (mark[child] == 1) return AGES_ERR_CORRUPT_DATA; // found a cycle
                mark[child] = 1;
                stack.push(child);
            } else {
                mark[v] = 2;
                out_order[done++] = v;
                stack.pop();
            }
        }
    }

    // The depth-first sort generates the order backwards.
    for (uint32_t i = 0; i < done / 2; ++i) {
        const uint32_t t = out_order[i];
        out_order[i] = out_order[done - 1 - i];
        out_order[done - 1 - i] = t;
    }
    return AGES_OK;
}

} // namespace ag
} // namespace ages
