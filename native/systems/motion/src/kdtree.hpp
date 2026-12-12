// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A flat KD-tree over row-major float points: median splits, leaves of at most
// `leaf_max` points, k nearest neighbours by squared distance. Results are
// exact and deterministic (equal distances order by point index). The tree is
// two arrays with no pointers, so it is stored in a database blob as it is.
#ifndef AGES_MOTION_KDTREE_HPP
#define AGES_MOTION_KDTREE_HPP

#include <stdint.h>

#include "ages/core/array.hpp"

namespace ages {
namespace motion {

struct KdNode {
    // leaf: points order[first..last). split: children are nodes `first` and `last`.
    uint32_t first, last;
    float split;
    int32_t dim;  // -1 = leaf
};

struct Neighbor {
    float distance_sq;
    uint32_t index;
};

// `order` gets the point permutation. Nodes are in depth-first order (every
// child after its parent). False on out of memory or bad arguments.
bool kd_build(Host host, const float* points, uint32_t count, uint32_t dims, uint32_t leaf_max,
              Array<KdNode>* nodes, Array<uint32_t>* order);

// True if the arrays form a tree over `count` points that kd_search can walk.
bool kd_valid(const KdNode* nodes, uint32_t node_count, const uint32_t* order, uint32_t count, uint32_t dims);

// The `k` nearest points, ascending, in out[0..return). `out` holds k entries.
uint32_t kd_search(const KdNode* nodes, uint32_t node_count, const uint32_t* order, const float* points,
                   uint32_t dims, const float* query, uint32_t k, Neighbor* out);

// Bounded max-heap on (distance, index) used by the searches.
void neighbor_offer(Neighbor* heap, uint32_t* size, uint32_t capacity, Neighbor n);
void neighbor_sort(Neighbor* heap, uint32_t size);  // ascending

}  // namespace motion
}  // namespace ages

#endif
