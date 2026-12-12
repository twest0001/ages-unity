// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Uniform grid over the ground plane for avoidance neighbour queries.
#include "nav_internal.hpp"

namespace ages {
namespace nav {

namespace {

bool before(const GridItem& a, const GridItem& b)
{
    if (a.cx != b.cx) return a.cx < b.cx;
    if (a.cz != b.cz) return a.cz < b.cz;
    return a.agent < b.agent;
}

void sift_down(GridItem* items, uint32_t root, uint32_t count)
{
    for (;;) {
        uint32_t child = root * 2 + 1;
        if (child >= count) return;
        if (child + 1 < count && before(items[child], items[child + 1])) ++child;
        if (!before(items[root], items[child])) return;
        const GridItem t = items[root];
        items[root] = items[child];
        items[child] = t;
        root = child;
    }
}

// The order is total (agent indices are unique), so the result does not depend
// on the algorithm.
void heap_sort(GridItem* items, uint32_t count)
{
    for (uint32_t i = count / 2; i > 0; --i) sift_down(items, i - 1, count);
    for (uint32_t n = count; n > 1; --n) {
        const GridItem t = items[0];
        items[0] = items[n - 1];
        items[n - 1] = t;
        sift_down(items, 0, n - 1);
    }
}

// Clamped so a far-away or NaN position cannot overflow the conversion.
int32_t cell_of(float v, float cell_size)
{
    const float c = v / cell_size;
    if (!(c > -1.0e9f)) return -1000000000;
    if (c > 1.0e9f) return 1000000000;
    const int32_t i = int32_t(c);
    return float(i) > c ? i - 1 : i;
}

}  // namespace

bool NeighbourGrid::build(const SpaceMap& space, const ages_vec3* positions, uint32_t count, float cell_size)
{
    cell_size_ = cell_size > 1.0e-6f ? cell_size : 1.0e-6f;
    if (!items_.resize(count)) return false;
    for (uint32_t i = 0; i < count; ++i) {
        GridItem& it = items_[i];
        it.cx = cell_of(dmath::dot(positions[i], space.right), cell_size_);
        it.cz = cell_of(dmath::dot(positions[i], space.forward), cell_size_);
        it.agent = i;
        it._pad = 0;
    }
    heap_sort(items_.data(), count);
    return true;
}

uint32_t NeighbourGrid::lower_bound(int32_t cx, int32_t cz) const
{
    uint32_t lo = 0, hi = items_.size();
    const GridItem key = {cx, cz, 0, 0};
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (before(items_[mid], key))
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

uint32_t NeighbourGrid::query(const SpaceMap& space, const ages_vec3* positions, uint32_t self, float radius,
                              float max_height, Neighbour* out, uint32_t capacity) const
{
    if (!capacity) return 0;
    const ages_vec3 p = positions[self];
    const int32_t cx = cell_of(dmath::dot(p, space.right), cell_size_);
    const int32_t cz = cell_of(dmath::dot(p, space.forward), cell_size_);
    const float radius_sq = radius * radius;
    uint32_t n = 0;
    for (int32_t x = cx - 1; x <= cx + 1; ++x) {
        for (int32_t z = cz - 1; z <= cz + 1; ++z) {
            for (uint32_t i = lower_bound(x, z); i < items_.size(); ++i) {
                const GridItem& it = items_[i];
                if (it.cx != x || it.cz != z) break;
                if (it.agent == self) continue;
                const ages_vec3 d = dmath::sub(positions[it.agent], p);
                const float height = dmath::dot(d, space.up);
                if (!(height <= max_height && height >= -max_height)) continue;
                const float dist_sq = dmath::length_sq(d);
                if (!(dist_sq <= radius_sq)) continue;
                // Insert into the sorted result.
                uint32_t at = n;
                while (at > 0 && (dist_sq < out[at - 1].dist_sq ||
                                  (dist_sq == out[at - 1].dist_sq && it.agent < out[at - 1].agent)))
                    --at;
                if (at >= capacity) continue;
                if (n < capacity) ++n;
                for (uint32_t j = n - 1; j > at; --j) out[j] = out[j - 1];
                out[at].dist_sq = dist_sq;
                out[at].agent = it.agent;
            }
        }
    }
    return n;
}

}  // namespace nav
}  // namespace ages
