// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/PoseSearch/Source/Runtime/Public/PoseSearch/VPTree.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "vptree.hpp"

#include "ages/core/dmath.hpp"
#include "ages/core/rng.hpp"

namespace ages {
namespace motion {
namespace mm {

namespace {

float distance_sq(const float* a, const float* b, const float* weights_sqrt, uint32_t dims)
{
    float sum = 0.0f;
    for (uint32_t d = 0; d < dims; ++d) {
        const float x = (a[d] - b[d]) * weights_sqrt[d];
        sum += x * x;
    }
    return sum;
}

struct Builder {
    const float* values;
    const float* weights_sqrt;
    uint32_t dims;
    Array<VpNode>& nodes;
    Neighbor* items;  // distance_sq holds the distance to the vantage point
    Neighbor* sorted;
    Rng rng;

    // Builds the subtree of items[first, first + n); returns its node or -1.
    int32_t build(uint32_t first, uint32_t n)
    {
        if (n == 0) return -1;
        const int32_t node = int32_t(nodes.size());
        if (!nodes.push(VpNode{0, 0.0f, -1, -1})) return -1;
        Neighbor* part = items + first;
        const uint32_t pick = rng.next_below(n);
        const Neighbor vantage = part[pick];
        part[pick] = part[0];
        part[0] = vantage;
        nodes[node].pose = vantage.index;
        if (n == 1) return node;

        const float* v = values + uint64_t(vantage.index) * dims;
        uint32_t size = 0;
        for (uint32_t i = 1; i < n; ++i) {
            Neighbor item = part[i];
            item.distance_sq = dmath::sqrt(
                distance_sq(v, values + uint64_t(item.index) * dims, weights_sqrt, dims));
            neighbor_offer(sorted, &size, n - 1, item);
        }
        neighbor_sort(sorted, size);
        for (uint32_t i = 0; i < size; ++i) part[1 + i] = sorted[i];
        const uint32_t median = n / 2;
        nodes[node].radius = part[median > 1 ? median - 1 : 1].distance_sq;
        const uint32_t inner_count = median - 1;
        const int32_t inner = build(first + 1, inner_count);
        const int32_t outer = build(first + median, n - median);
        nodes[node].inner = inner;
        nodes[node].outer = outer;
        return node;
    }
};

}  // namespace

bool vp_build(Host host, const float* values, const float* weights_sqrt, uint32_t dims,
              const uint32_t* poses, uint32_t count, Array<VpNode>* nodes)
{
    Array<Neighbor> items(host, AGES_MEM_TEMP), sorted(host, AGES_MEM_TEMP);
    if (!items.resize(count) || !sorted.resize(count) || !nodes->reserve(count)) return false;
    for (uint32_t i = 0; i < count; ++i) items[i] = Neighbor{0.0f, poses[i]};
    Builder b = {values, weights_sqrt, dims, *nodes, items.data(), sorted.data(), Rng(0x5650545245455345ull)};
    b.build(0, count);
    return nodes->size() == count;
}

bool vp_valid(Host host, const VpNode* nodes, uint32_t node_count, uint32_t pose_count)
{
    Array<uint32_t> depth(host, AGES_MEM_TEMP);
    if (!depth.resize(node_count)) return false;
    for (uint32_t i = 0; i < node_count; ++i) {
        const VpNode& n = nodes[i];
        if (n.pose >= pose_count || !(n.radius >= 0.0f)) return false;
        const int32_t children[2] = {n.inner, n.outer};
        for (int32_t c : children) {
            if (c == -1) continue;
            // Children follow their parent and have only one.
            if (c <= int32_t(i) || uint32_t(c) >= node_count || depth[c]) return false;
            depth[c] = depth[i] + 1;
            if (depth[c] >= kVpMaxDepth) return false;
        }
    }
    return true;
}

uint32_t vp_search(const VpNode* nodes, uint32_t node_count, const float* values, const float* weights_sqrt,
                   uint32_t dims, const float* query, uint32_t k, Neighbor* out)
{
    if (!node_count || !k) return 0;
    uint32_t size = 0;
    float tau = 3.4e38f;  // distance to beat once the set is full
    int32_t stack[kVpMaxDepth * 2];
    uint32_t top = 0;
    stack[top++] = 0;
    while (top) {
        const VpNode& node = nodes[stack[--top]];
        const float sq = distance_sq(query, values + uint64_t(node.pose) * dims, weights_sqrt, dims);
        const float d = dmath::sqrt(sq);
        if (d <= tau) {
            neighbor_offer(out, &size, k, Neighbor{sq, node.pose});
            if (size == k) tau = dmath::sqrt(out[0].distance_sq);
        }
        // The child on the query's own side is searched first.
        const bool inside = d < node.radius;
        const int32_t near = inside ? node.inner : node.outer;
        const int32_t far = inside ? node.outer : node.inner;
        const bool visit_far = inside ? d >= node.radius - tau : d <= node.radius + tau;
        if (far != -1 && visit_far && top < kVpMaxDepth * 2) stack[top++] = far;
        if (near != -1 && top < kVpMaxDepth * 2) stack[top++] = near;
    }
    neighbor_sort(out, size);
    return size;
}

}  // namespace mm
}  // namespace motion
}  // namespace ages
