// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code: nearest-hit rays against one mesh's triangles (a median-split
// BVH), for the card builder.
#ifndef AGES_GI_RAYS_HPP
#define AGES_GI_RAYS_HPP

#include "gi_internal.hpp"

namespace ages {
namespace gi {

constexpr uint32_t kNoTriangle = 0xFFFFFFFFu;

struct RayTri {
    ages_vec3 v0, e1, e2;  // vertex and the two edges from it
};

struct RayHit {
    float t;
    uint32_t triangle;  // kNoTriangle: miss
};

class RayMesh {
public:
    explicit RayMesh(Host host) : host_(host), tris_(host, AGES_MEM_TEMP), order_(host, AGES_MEM_TEMP), nodes_(host, AGES_MEM_TEMP) {}

    bool add(const RayTri& tri) { return tris_.push(tri); }
    bool build();
    uint32_t size() const { return tris_.size(); }
    const RayTri& triangle(uint32_t i) const { return tris_[i]; }

    // Nearest hit with t >= t_near, ignoring triangle `skip`. Both sides of a
    // triangle are hit.
    RayHit trace(const ages_vec3& origin, const ages_vec3& direction, float t_near, uint32_t skip) const;

private:
    struct Node {
        float lo[3], hi[3];
        uint32_t first;  // leaf: first slot of order_; inner: right child (left is next)
        uint32_t count;  // 0 for inner nodes
    };
    bool split(uint32_t begin, uint32_t end, Array<uint64_t>& keys);

    Host host_;
    Array<RayTri> tris_;
    Array<uint32_t> order_;
    Array<Node> nodes_;
};

}  // namespace gi
}  // namespace ages

#endif
