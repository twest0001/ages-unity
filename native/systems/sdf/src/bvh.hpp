// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A small median-split bounding volume hierarchy of ages_sdf: over triangles for
// baking (closest point, first hit) and over instance bounds for the scene.
#ifndef AGES_SDF_BVH_HPP
#define AGES_SDF_BVH_HPP

#include "ages/ages_abi.h"
#include "ages/core/array.hpp"

namespace ages::sdf {

struct Aabb {
    float min[3];
    float max[3];
};

struct TreeNode {
    Aabb box;
    uint32_t first;  // leaf: first item in the order; inner: left child (right = first + 1)
    uint32_t count;  // items in a leaf, 0 for an inner node
};

// Builds nodes[0] as the root and `order`, a permutation of [0, count). With
// count == 0 both stay empty. False when out of memory. Deterministic.
bool tree_build(Host host, const Aabb* items, uint32_t count, uint32_t leaf_size, Array<TreeNode>& nodes,
                Array<uint32_t>& order);

float box_distance_sq(const Aabb& box, const float point[3]);

struct Triangle {
    ages_vec3 a, b, c;  // front face along cross(b - a, c - a)
    uint32_t two_sided;
};

struct TriangleBvh {
    Array<TreeNode> nodes;
    Array<Triangle> triangles;  // in leaf order
};

// Takes `count` triangles (copied, reordered).
bool triangle_bvh_build(Host host, const Triangle* triangles, uint32_t count, TriangleBvh& out);

// Squared distance to the closest triangle; a value > max_sq when none is that near.
float triangle_closest_sq(const TriangleBvh& bvh, const float point[3], float max_sq);

// Nearest hit of origin + t * dir, t in [0, 1]. Double sided.
bool triangle_first_hit(const TriangleBvh& bvh, const float origin[3], const float dir[3], bool* out_back_face,
                        bool* out_two_sided);

}  // namespace ages::sdf

#endif
