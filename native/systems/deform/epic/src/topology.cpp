// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/Rendering/SkeletalMeshHalfEdgeBuffer.cpp,
//           Engine/Plugins/Animation/DeformerGraph/Source/OptimusCore/Private/DataInterfaces/OptimusDataInterfaceConnectivity.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: edges are keyed by welded vertex index instead of by position and
// grouped by sorting instead of a hash map; an unused vertex gets -1; the walk
// to a vertex's head edge is bounded; one mesh section.

#include <stdlib.h>
#include <string.h>

#include "ages/epic/ages_deform_epic.h"

namespace ages {
namespace deform {
namespace epic {
namespace {

constexpr uint32_t kNone = 0xFFFFFFFFu;
constexpr uint32_t kMaxAdjacency = 12;

struct Edge {
    uint32_t a, b;  // welded ends, a <= b
    uint32_t index;
};

int compare_edges(const void* x, const void* y)
{
    const Edge& l = *static_cast<const Edge*>(x);
    const Edge& r = *static_cast<const Edge*>(y);
    if (l.a != r.a) return l.a < r.a ? -1 : 1;
    if (l.b != r.b) return l.b < r.b ? -1 : 1;
    return l.index < r.index ? -1 : (l.index > r.index ? 1 : 0);
}

}  // namespace

bool build_half_edges(Host host, const uint32_t* rep, uint32_t vertex_count, const uint32_t* indices,
                      uint32_t index_count, int32_t* vertex_edge, int32_t* twins)
{
    Array<Edge> edges(host, AGES_MEM_TEMP);
    if (!edges.resize(index_count)) return false;
    for (uint32_t e = 0; e < index_count; ++e) {
        const uint32_t from = rep[indices[e]];
        const uint32_t to = rep[indices[e / 3 * 3 + (e + 1) % 3]];
        edges[e] = Edge{from < to ? from : to, from < to ? to : from, e};
        twins[e] = -1;
    }
    if (index_count) qsort(edges.data(), index_count, sizeof(Edge), compare_edges);

    // The second sighting of an edge pairs with the first. A third starts a new
    // pair, so good twins can still be met on non-manifold geometry.
    uint32_t first = kNone;
    for (uint32_t i = 0; i < index_count; ++i) {
        if (i == 0 || edges[i].a != edges[i - 1].a || edges[i].b != edges[i - 1].b || first == kNone) {
            first = edges[i].index;
            continue;
        }
        const uint32_t second = edges[i].index;
        twins[first] = static_cast<int32_t>(second);
        twins[second] = static_cast<int32_t>(first);
        first = kNone;
    }

    // Corners of each vertex, in index order.
    Array<uint32_t> start(host, AGES_MEM_TEMP);
    Array<uint32_t> corners(host, AGES_MEM_TEMP);
    if (!start.resize(vertex_count + 1) || !corners.resize(index_count)) return false;
    for (uint32_t e = 0; e < index_count; ++e) ++start[indices[e] + 1];
    for (uint32_t v = 0; v < vertex_count; ++v) start[v + 1] += start[v];
    Array<uint32_t> at(host, AGES_MEM_TEMP);
    if (!at.append(start.data(), vertex_count)) return false;
    for (uint32_t e = 0; e < index_count; ++e) corners[at[indices[e]]++] = e;

    // Walk backwards round the vertex to the head of an open fan.
    for (uint32_t v = 0; v < vertex_count; ++v) {
        const uint32_t count = start[v + 1] - start[v];
        if (!count) {
            vertex_edge[v] = -1;
            continue;
        }
        const int32_t begin = static_cast<int32_t>(corners[start[v]]);
        int32_t edge = begin;
        for (uint32_t step = 0; step <= count; ++step) {
            const int32_t previous = edge;
            edge = twins[edge / 3 * 3 + (edge + 2) % 3];
            if (edge == begin) break;
            bool mine = false;
            for (uint32_t i = start[v]; edge >= 0 && i < start[v + 1] && !mine; ++i)
                mine = corners[i] == static_cast<uint32_t>(edge);
            if (!mine) {
                edge = previous;
                break;
            }
        }
        vertex_edge[v] = edge;
    }
    return true;
}

void build_neighbours(const uint32_t* rep, uint32_t vertex_count, const uint32_t* indices, uint32_t index_count,
                      uint32_t* out, uint32_t* dropped)
{
    memset(out, 0xFF, size_t(vertex_count) * kMaxAdjacency * sizeof(uint32_t));
    *dropped = 0;
    for (uint32_t corner = 0; corner < index_count; ++corner) {
        const uint32_t i = corner % 3;
        const uint32_t* v = indices + corner - i;
        uint32_t* row = out + size_t(rep[v[i]]) * kMaxAdjacency;
        for (uint32_t a = 1; a < 3; ++a) {
            const uint32_t neighbour = v[(i + a) % 3];
            uint32_t at = 0;
            while (at < kMaxAdjacency && row[at] < neighbour) ++at;
            if (at < kMaxAdjacency && row[at] == neighbour) continue;
            if (row[kMaxAdjacency - 1] != kNone) ++*dropped;
            if (at == kMaxAdjacency) continue;
            for (uint32_t s = kMaxAdjacency - 1; s > at; --s) row[s] = row[s - 1];
            row[at] = neighbour;
        }
    }
    for (uint32_t v = 0; v < vertex_count; ++v)
        if (rep[v] != v)
            memcpy(out + size_t(v) * kMaxAdjacency, out + size_t(rep[v]) * kMaxAdjacency,
                   kMaxAdjacency * sizeof(uint32_t));
}

}  // namespace epic
}  // namespace deform
}  // namespace ages
