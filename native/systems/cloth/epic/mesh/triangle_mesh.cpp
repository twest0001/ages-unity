// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/TriangleMesh.cpp (GetPointToTriangleMap,
//   GetUniqueAdjacentElements, GetSegmentMesh), SegmentMesh.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changed from 5.9: hash maps are replaced by sorting, edges are stored sorted, and
// bending elements keep 5.9's order (edges by first appearance in the triangle
// list, then opposite-point pairs in insertion order).

#include "triangle_mesh.hpp"

#include "../cook/sort.hpp"

namespace ages {
namespace cloth {

void Topology::init(Host host)
{
    elements.init(host, AGES_MEM_TEMP);
    edges.init(host, AGES_MEM_TEMP);
    bending_elements.init(host, AGES_MEM_TEMP);
    crossing_edges.init(host, AGES_MEM_TEMP);
    point_to_triangle_offsets.init(host, AGES_MEM_TEMP);
    point_to_triangle.init(host, AGES_MEM_TEMP);
}

TriangleMeshView Topology::view() const
{
    TriangleMeshView v;
    v.elements = {elements.data(), int32_t(elements.size())};
    v.edges = {edges.data(), int32_t(edges.size())};
    v.bending_elements = {bending_elements.data(), int32_t(bending_elements.size())};
    v.crossing_edges = {crossing_edges.data(), int32_t(crossing_edges.size())};
    v.point_to_triangle_offsets = {point_to_triangle_offsets.data(), int32_t(point_to_triangle_offsets.size())};
    v.point_to_triangle = {point_to_triangle.data(), int32_t(point_to_triangle.size())};
    return v;
}

namespace {

// One (edge, opposite point) occurrence, in element order.
struct Occurrence {
    int32_t a, b;        // edge, a < b
    int32_t opposite;
    int32_t sequence;    // 3 * element + corner
    int32_t flipped;     // the element traverses the edge from b to a
};

struct Group {
    int32_t first;       // sequence of the first occurrence
    int32_t begin, end;  // range in the sorted occurrences
};

}  // namespace

bool build_topology(Host host, Topology& t, int32_t particle_count)
{
    const uint32_t tri_count = t.elements.size();

    // Point-to-triangle CSR.
    if (!t.point_to_triangle_offsets.resize(uint32_t(particle_count) + 1)) return false;
    int32_t* offsets = t.point_to_triangle_offsets.data();
    for (uint32_t i = 0; i < tri_count; ++i)
        for (int c = 0; c < 3; ++c) ++offsets[t.elements[i].v[c] + 1];
    for (int32_t p = 0; p < particle_count; ++p) offsets[p + 1] += offsets[p];
    if (!t.point_to_triangle.resize(tri_count * 3)) return false;
    {
        Array<int32_t> cursor(host, AGES_MEM_TEMP);
        if (!cursor.append(offsets, uint32_t(particle_count))) return false;
        for (uint32_t i = 0; i < tri_count; ++i)
            for (int c = 0; c < 3; ++c) t.point_to_triangle[uint32_t(cursor[uint32_t(t.elements[i].v[c])]++)] = int32_t(i);
    }

    Array<Occurrence> occurrences(host, AGES_MEM_TEMP);
    if (!occurrences.resize(tri_count * 3)) return false;
    for (uint32_t i = 0; i < tri_count; ++i) {
        const Tri& e = t.elements[i];
        for (int c = 0; c < 3; ++c) {
            const int32_t p0 = e.v[c], p1 = e.v[(c + 1) % 3];
            Occurrence& o = occurrences[i * 3 + uint32_t(c)];
            o.a = p0 < p1 ? p0 : p1;
            o.b = p0 < p1 ? p1 : p0;
            o.opposite = e.v[(c + 2) % 3];
            o.sequence = int32_t(i * 3 + uint32_t(c));
            o.flipped = p0 > p1 ? 1 : 0;
        }
    }
    sort(occurrences.data(), occurrences.size(), [](const Occurrence& x, const Occurrence& y) {
        if (x.a != y.a) return x.a < y.a;
        if (x.b != y.b) return x.b < y.b;
        return x.sequence < y.sequence;
    });

    Array<Group> groups(host, AGES_MEM_TEMP);
    for (uint32_t begin = 0; begin < occurrences.size();) {
        uint32_t end = begin + 1;
        while (end < occurrences.size() && occurrences[end].a == occurrences[begin].a &&
               occurrences[end].b == occurrences[begin].b)
            ++end;
        // Sorted by (a, b): the edge list comes out sorted and unique.
        if (!t.edges.push(occurrences[begin].a) || !t.edges.push(occurrences[begin].b)) return false;
        if (!groups.push(Group{occurrences[begin].sequence, int32_t(begin), int32_t(end)})) return false;
        begin = end;
    }
    sort(groups.data(), groups.size(), [](const Group& x, const Group& y) { return x.first < y.first; });

    Array<Occurrence> unique(host, AGES_MEM_TEMP);
    for (const Group& g : groups) {
        unique.clear();
        for (int32_t i = g.begin; i < g.end; ++i) {  // TArray::AddUnique of (opposite, flipped)
            const Occurrence& o = occurrences[uint32_t(i)];
            bool seen = false;
            for (const Occurrence& u : unique) seen |= u.opposite == o.opposite && u.flipped == o.flipped;
            if (!seen && !unique.push(o)) return false;
        }
        for (uint32_t i0 = 0; i0 < unique.size(); ++i0) {
            for (uint32_t i1 = i0 + 1; i1 < unique.size(); ++i1) {
                const Occurrence& o0 = unique[i0];
                const Occurrence& o1 = unique[i1];
                int32_t q2, q3;
                if (!o0.flipped && o1.flipped) {  // unflipped opposite point before flipped
                    q2 = o0.opposite, q3 = o1.opposite;
                } else if (o0.flipped && !o1.flipped) {
                    q2 = o1.opposite, q3 = o0.opposite;
                } else {  // both the same: lowest first
                    q2 = o0.opposite < o1.opposite ? o0.opposite : o1.opposite;
                    q3 = o0.opposite < o1.opposite ? o1.opposite : o0.opposite;
                }
                // A duplicated triangle gives q2 == q3, which is no bending element.
                if (q2 == q3) continue;
                const int32_t quad[4] = {o0.a, o0.b, q2, q3};
                if (!t.bending_elements.append(quad, 4) || !t.crossing_edges.push(q2) || !t.crossing_edges.push(q3))
                    return false;
            }
        }
    }
    return true;
}

}  // namespace cloth
}  // namespace ages
