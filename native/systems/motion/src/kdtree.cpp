// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "src/kdtree.hpp"

namespace ages {
namespace motion {

namespace {

constexpr uint32_t kMaxDepth = 64;

inline bool farther(const Neighbor& a, const Neighbor& b)
{
    return a.distance_sq > b.distance_sq || (a.distance_sq == b.distance_sq && a.index > b.index);
}

void sift_down(Neighbor* heap, uint32_t size, uint32_t i)
{
    for (;;) {
        uint32_t big = i;
        const uint32_t l = 2 * i + 1, r = l + 1;
        if (l < size && farther(heap[l], heap[big])) big = l;
        if (r < size && farther(heap[r], heap[big])) big = r;
        if (big == i) return;
        const Neighbor t = heap[i];
        heap[i] = heap[big];
        heap[big] = t;
        i = big;
    }
}

struct Builder {
    const float* points;
    uint32_t dims;
    uint32_t leaf_max;
    Array<KdNode>* nodes;
    uint32_t* order;

    float value(uint32_t point, uint32_t dim) const { return points[uint64_t(point) * dims + dim]; }

    // Order by (value, index) so duplicates split the same way everywhere.
    bool less(uint32_t a, uint32_t b, uint32_t dim) const
    {
        const float va = value(a, dim), vb = value(b, dim);
        return va < vb || (va == vb && a < b);
    }

    void swap(uint32_t a, uint32_t b)
    {
        const uint32_t t = order[a];
        order[a] = order[b];
        order[b] = t;
    }

    // Quickselect: order[nth] is the element a sort would put there. The keys are
    // unique, so every round removes at least the pivot.
    void select(uint32_t begin, uint32_t end, uint32_t nth, uint32_t dim)
    {
        while (end - begin > 1) {
            swap(begin + (end - begin) / 2, end - 1);
            const uint32_t pivot = order[end - 1];
            uint32_t at = begin;
            for (uint32_t i = begin; i + 1 < end; ++i)
                if (less(order[i], pivot, dim)) swap(i, at++);
            swap(at, end - 1);
            if (nth == at) return;
            if (nth < at)
                end = at;
            else
                begin = at + 1;
        }
    }

    bool build(uint32_t begin, uint32_t end, uint32_t depth)
    {
        const uint32_t at = nodes->size();
        if (!nodes->push(KdNode{begin, end, 0.0f, -1})) return false;
        if (end - begin <= leaf_max || depth + 1 >= kMaxDepth) return true;
        uint32_t best = 0;
        float spread = 0.0f;
        for (uint32_t d = 0; d < dims; ++d) {
            float lo = value(order[begin], d), hi = lo;
            for (uint32_t i = begin + 1; i < end; ++i) {
                const float v = value(order[i], d);
                if (v < lo) lo = v;
                if (v > hi) hi = v;
            }
            if (hi - lo > spread) {
                spread = hi - lo;
                best = d;
            }
        }
        if (!(spread > 0.0f)) return true;  // all points equal: one leaf
        const uint32_t mid = begin + (end - begin) / 2;
        select(begin, end, mid, best);
        const float split = value(order[mid], best);
        const uint32_t left = nodes->size();
        if (!build(begin, mid, depth + 1)) return false;
        const uint32_t right = nodes->size();
        if (!build(mid, end, depth + 1)) return false;
        (*nodes)[at] = KdNode{left, right, split, int32_t(best)};
        return true;
    }
};

}  // namespace

void neighbor_offer(Neighbor* heap, uint32_t* size, uint32_t capacity, Neighbor n)
{
    if (*size < capacity) {
        uint32_t i = (*size)++;
        heap[i] = n;
        while (i && farther(heap[i], heap[(i - 1) / 2])) {
            const uint32_t p = (i - 1) / 2;
            const Neighbor t = heap[i];
            heap[i] = heap[p];
            heap[p] = t;
            i = p;
        }
    } else if (capacity && farther(heap[0], n)) {
        heap[0] = n;
        sift_down(heap, *size, 0);
    }
}

void neighbor_sort(Neighbor* heap, uint32_t size)
{
    while (size > 1) {
        --size;
        const Neighbor t = heap[0];
        heap[0] = heap[size];
        heap[size] = t;
        sift_down(heap, size, 0);
    }
}

bool kd_build(Host host, const float* points, uint32_t count, uint32_t dims, uint32_t leaf_max,
              Array<KdNode>* nodes, Array<uint32_t>* order)
{
    if (!points || !count || !dims || !nodes || !order) return false;
    nodes->init(host, AGES_MEM_ASSET);
    order->init(host, AGES_MEM_ASSET);
    if (!order->resize(count)) return false;
    for (uint32_t i = 0; i < count; ++i) (*order)[i] = i;
    Builder b{points, dims, leaf_max ? leaf_max : 16u, nodes, order->data()};
    return b.build(0, count, 0);
}

bool kd_valid(const KdNode* nodes, uint32_t node_count, const uint32_t* order, uint32_t count, uint32_t dims)
{
    if (!nodes || !node_count || !order || !count) return false;
    for (uint32_t i = 0; i < count; ++i)
        if (order[i] >= count) return false;
    for (uint32_t i = 0; i < node_count; ++i) {
        const KdNode& n = nodes[i];
        if (n.dim < -1 || n.dim >= int64_t(dims)) return false;
        if (n.dim < 0) {
            if (n.first > n.last || n.last > count) return false;
        } else if (n.first <= i || n.last <= i || n.first >= node_count || n.last >= node_count) {
            return false;
        }
    }
    return true;
}

uint32_t kd_search(const KdNode* nodes, uint32_t node_count, const uint32_t* order, const float* points,
                   uint32_t dims, const float* query, uint32_t k, Neighbor* out)
{
    if (!node_count || !k) return 0;
    struct Pending {
        uint32_t node;
        float bound;
    };
    Pending stack[2 * kMaxDepth];
    uint32_t top = 0, size = 0;
    stack[top++] = Pending{0, 0.0f};
    // A tree from a blob may share children; the visit budget bounds the walk.
    uint64_t budget = 2ull * node_count;
    while (top && budget--) {
        const Pending p = stack[--top];
        if (size == k && p.bound > out[0].distance_sq) continue;
        const KdNode& n = nodes[p.node];
        if (n.dim < 0) {
            for (uint32_t i = n.first; i < n.last; ++i) {
                const uint32_t point = order[i];
                const float* v = points + uint64_t(point) * dims;
                float sum = 0.0f;
                for (uint32_t d = 0; d < dims; ++d) {
                    const float diff = query[d] - v[d];
                    sum += diff * diff;
                }
                neighbor_offer(out, &size, k, Neighbor{sum, point});
            }
            continue;
        }
        const float diff = query[n.dim] - n.split;
        const float far_bound = diff * diff > p.bound ? diff * diff : p.bound;
        if (top + 2 > 2 * kMaxDepth) break;
        stack[top++] = Pending{diff < 0.0f ? n.last : n.first, far_bound};
        stack[top++] = Pending{diff < 0.0f ? n.first : n.last, p.bound};
    }
    neighbor_sort(out, size);
    return size;
}

}  // namespace motion
}  // namespace ages
