// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/ClothingSystemRuntimeCommon/Private/ClothTetherData.cpp,
//   Public/ClothTetherData.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changed from 5.9:
//  - Islands are ordered by their first particle in the triangle list; hash maps
//    become arrays, and each batch is ordered by dynamic particle index.
//  - Dijkstra requeues a node whose distance drops (5.9 leaves its heap order
//    stale), so geodesic distances are true shortest paths.
//  - Per island only the best seed per particle is kept (same result, no
//    seeds x particles table). Distance ties go to the earlier seed.

#include "ages/cloth/mesh.hpp"
#include "ages/core/array.hpp"

#include "asset_view.hpp"
#include "cook.hpp"
#include "sort.hpp"

namespace ages {
namespace cloth {

namespace {

struct Candidate {
    Real distance;
    int32_t kinematic;
    int32_t order;  // island / seed order, for ties
};

struct HeapEntry {
    Real distance;
    int32_t node;
};

bool heap_before(const HeapEntry& a, const HeapEntry& b)
{
    return a.distance != b.distance ? a.distance < b.distance : a.node < b.node;
}

bool heap_push(Array<HeapEntry>& heap, HeapEntry e)
{
    if (!heap.push(e)) return false;
    uint32_t i = heap.size() - 1;
    while (i > 0) {
        const uint32_t parent = (i - 1) / 2;
        if (!heap_before(heap[i], heap[parent])) break;
        const HeapEntry t = heap[i];
        heap[i] = heap[parent];
        heap[parent] = t;
        i = parent;
    }
    return true;
}

HeapEntry heap_pop(Array<HeapEntry>& heap)
{
    const HeapEntry top = heap[0];
    heap[0] = heap.back();
    heap.pop();
    const uint32_t n = heap.size();
    for (uint32_t i = 0; i * 2 + 1 < n;) {
        uint32_t child = i * 2 + 1;
        if (child + 1 < n && heap_before(heap[child + 1], heap[child])) ++child;
        if (!heap_before(heap[child], heap[i])) break;
        const HeapEntry t = heap[i];
        heap[i] = heap[child];
        heap[child] = t;
        i = child;
    }
    return top;
}

Real distance(const Vec3& a, const Vec3& b) { return (a - b).size(); }

}  // namespace

// Writes at most kMaxTethersPerParticle tethers per dynamic particle, grouped into
// batches (batch s = the s-th tether of every particle); out_batch_offsets takes
// kMaxTethersPerParticle + 1 entries. Returns the tether count, or -1 when out of
// memory or `capacity` is too small.
int32_t generate_tethers(HostAllocator& alloc, View<const Vec3> positions, const TriangleMeshView& mesh,
                         View<const Real> max_distances, View<const Real> tether_ends_mask, uint32_t geodesic,
                         Tether* out_tethers, int32_t capacity, int32_t* out_batch_offsets)
{
    for (int32_t i = 0; i <= kMaxTethersPerParticle; ++i) out_batch_offsets[i] = 0;
    const int32_t n = positions.count;
    if (!n || max_distances.count != n) return 0;
    const Host host(alloc.host);
    const bool has_mask = tether_ends_mask.count == n;

    auto is_kinematic = [&](int32_t i) { return max_distances[i] < kKinematicDistance; };
    auto is_end = [&](int32_t i) { return is_kinematic(i) && (!has_mask || tether_ends_mask[i] < kKinematicDistance); };

    // Neighbours as CSR (each direction once), nodes in order of first appearance.
    Array<int32_t> nodes(host, AGES_MEM_TEMP), offsets(host, AGES_MEM_TEMP), neighbours(host, AGES_MEM_TEMP),
        counts(host, AGES_MEM_TEMP);
    Array<uint8_t> seen(host, AGES_MEM_TEMP);
    if (!seen.resize(uint32_t(n)) || !counts.resize(uint32_t(n)) || !offsets.resize(uint32_t(n) + 1)) return -1;
    for (int32_t t = 0; t < mesh.elements.count; ++t) {
        for (int c = 0; c < 3; ++c) {
            const int32_t v = mesh.elements[t].v[c];
            if (!seen[uint32_t(v)]) {
                seen[uint32_t(v)] = 1;
                if (!nodes.push(v)) return -1;
            }
        }
    }
    for (int32_t e = 0; e < mesh.edges.count; e += 2) {
        ++counts[uint32_t(mesh.edges[e])];
        ++counts[uint32_t(mesh.edges[e + 1])];
    }
    for (int32_t i = 0; i < n; ++i) offsets[uint32_t(i) + 1] = offsets[uint32_t(i)] + counts[uint32_t(i)];
    if (!neighbours.resize(uint32_t(offsets[uint32_t(n)]))) return -1;
    for (int32_t i = 0; i < n; ++i) counts[uint32_t(i)] = offsets[uint32_t(i)];
    for (int32_t e = 0; e < mesh.edges.count; e += 2) {
        const int32_t a = mesh.edges[e], b = mesh.edges[e + 1];
        neighbours[uint32_t(counts[uint32_t(a)]++)] = b;
        neighbours[uint32_t(counts[uint32_t(b)]++)] = a;
    }

    // Ascending, so each batch lists every dynamic particle once and in order (the
    // blob validator checks it).
    Array<int32_t> dynamic(host, AGES_MEM_TEMP);
    for (int32_t v = 0; v < n; ++v)
        if (seen[uint32_t(v)] && !is_kinematic(v) && !dynamic.push(v)) return -1;

    // Islands of tether ends (connected through edges), as one list with offsets.
    Array<int32_t> members(host, AGES_MEM_TEMP), island_offsets(host, AGES_MEM_TEMP);
    for (int32_t i = 0; i < n; ++i) seen[uint32_t(i)] = 0;
    if (!island_offsets.push(0)) return -1;
    for (int32_t start : nodes) {
        if (seen[uint32_t(start)] || !is_end(start)) continue;
        seen[uint32_t(start)] = 1;
        const uint32_t first = members.size();
        if (!members.push(start)) return -1;
        for (uint32_t head = first; head < members.size(); ++head) {
            const int32_t v = members[head];
            for (int32_t k = offsets[uint32_t(v)]; k < offsets[uint32_t(v) + 1]; ++k) {
                const int32_t w = neighbours[uint32_t(k)];
                if (!seen[uint32_t(w)] && is_end(w)) {
                    seen[uint32_t(w)] = 1;
                    if (!members.push(w)) return -1;
                }
            }
        }
        if (!island_offsets.push(int32_t(members.size()))) return -1;
    }
    const uint32_t islands = island_offsets.size() - 1;
    if (!islands || dynamic.empty()) return 0;

    // Up to kMaxTethersPerParticle best candidates per dynamic particle.
    struct Slots {
        Candidate c[kMaxTethersPerParticle];
        int32_t count;
    };
    Array<Slots> slots(host, AGES_MEM_TEMP);
    if (!slots.resize(dynamic.size())) return -1;
    // Keeps the candidates sorted by (distance, order).
    auto insert = [](Slots& s, Candidate c) {
        int32_t at = s.count;
        while (at > 0 && (c.distance < s.c[at - 1].distance || (c.distance == s.c[at - 1].distance && c.order < s.c[at - 1].order)))
            --at;
        if (at >= kMaxTethersPerParticle) return;
        if (s.count < kMaxTethersPerParticle) ++s.count;
        for (int32_t k = s.count - 1; k > at; --k) s.c[k] = s.c[k - 1];
        s.c[at] = c;
    };

    if (!geodesic) {
        // Nearest end of each island (beeline). With no more islands than slots the
        // island order is kept, as 5.9 does.
        for (uint32_t d = 0; d < dynamic.size(); ++d) {
            const int32_t v = dynamic[d];
            for (uint32_t isle = 0; isle < islands; ++isle) {
                int32_t closest = -1;
                Real closest_sq = Real(3.4e38);
                for (int32_t k = island_offsets[isle]; k < island_offsets[isle + 1]; ++k) {
                    const Real sq = (positions[members[uint32_t(k)]] - positions[v]).size_squared();
                    if (sq < closest_sq) closest = members[uint32_t(k)], closest_sq = sq;
                }
                if (closest < 0) continue;
                const Candidate c = {distance(positions[closest], positions[v]), closest, int32_t(isle)};
                if (islands <= uint32_t(kMaxTethersPerParticle))
                    slots[d].c[slots[d].count++] = c;
                else
                    insert(slots[d], c);
            }
        }
    } else {
        Array<Real> geodesic_distance(host, AGES_MEM_TEMP), island_best(host, AGES_MEM_TEMP);
        Array<int32_t> island_seed(host, AGES_MEM_TEMP);
        Array<HeapEntry> heap(host, AGES_MEM_TEMP);
        if (!geodesic_distance.resize(uint32_t(n)) || !island_best.resize(dynamic.size()) || !island_seed.resize(dynamic.size()))
            return -1;
        const Real far = Real(3.4e38);
        for (uint32_t isle = 0; isle < islands; ++isle) {
            for (uint32_t d = 0; d < dynamic.size(); ++d) island_best[d] = far, island_seed[d] = -1;
            for (int32_t k = island_offsets[isle]; k < island_offsets[isle + 1]; ++k) {
                const int32_t seed = members[uint32_t(k)];
                bool borders = false;  // a seed needs a dynamic neighbour
                for (int32_t j = offsets[uint32_t(seed)]; j < offsets[uint32_t(seed) + 1]; ++j)
                    borders |= !is_kinematic(neighbours[uint32_t(j)]);
                if (!borders) continue;
                for (uint32_t d = 0; d < dynamic.size(); ++d) geodesic_distance[uint32_t(dynamic[d])] = far;
                heap.clear();
                if (!heap_push(heap, HeapEntry{0, seed})) return -1;
                while (!heap.empty()) {
                    const HeapEntry top = heap_pop(heap);
                    if (top.node != seed && top.distance > geodesic_distance[uint32_t(top.node)]) continue;  // stale
                    for (int32_t j = offsets[uint32_t(top.node)]; j < offsets[uint32_t(top.node) + 1]; ++j) {
                        const int32_t w = neighbours[uint32_t(j)];
                        if (is_kinematic(w)) continue;
                        const Real next = top.distance + distance(positions[w], positions[top.node]);
                        if (next < geodesic_distance[uint32_t(w)]) {
                            geodesic_distance[uint32_t(w)] = next;
                            if (!heap_push(heap, HeapEntry{next, w})) return -1;
                        }
                    }
                }
                for (uint32_t d = 0; d < dynamic.size(); ++d) {
                    const Real g = geodesic_distance[uint32_t(dynamic[d])];
                    if (g < island_best[d]) island_best[d] = g, island_seed[d] = seed;
                }
            }
            for (uint32_t d = 0; d < dynamic.size(); ++d)
                if (island_seed[d] >= 0) insert(slots[d], Candidate{island_best[d], island_seed[d], int32_t(isle)});
        }
    }

    int32_t total = 0;
    for (int32_t slot = 0; slot < kMaxTethersPerParticle; ++slot) {
        for (uint32_t d = 0; d < dynamic.size(); ++d) {
            if (slot >= slots[d].count) continue;
            if (total >= capacity) return -1;
            out_tethers[total++] = Tether{slots[d].c[slot].kinematic, dynamic[d], slots[d].c[slot].distance};
        }
        out_batch_offsets[slot + 1] = total;
    }
    return total;
}

}  // namespace cloth
}  // namespace ages
