// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "gi_rays.hpp"

namespace ages {
namespace gi {

namespace {

constexpr uint32_t kLeafTriangles = 4;

inline float component(const ages_vec3& v, uint32_t a) { return a == 0 ? v.x : a == 1 ? v.y : v.z; }

}  // namespace

bool RayMesh::build()
{
    nodes_.clear();
    order_.clear();
    const uint32_t count = tris_.size();
    if (!count) return true;
    Array<uint64_t> keys(host_, AGES_MEM_TEMP);
    if (!keys.resize(count) || !order_.resize(count)) return false;
    for (uint32_t i = 0; i < count; ++i) order_[i] = i;
    return split(0, count, keys);
}

// Median split on the longest axis of the centroid bounds. Depth is log2(n).
bool RayMesh::split(uint32_t begin, uint32_t end, Array<uint64_t>& keys)
{
    Node node = {};
    float clo[3], chi[3];
    for (uint32_t a = 0; a < 3; ++a) {
        node.lo[a] = clo[a] = __builtin_inff();
        node.hi[a] = chi[a] = -__builtin_inff();
    }
    for (uint32_t s = begin; s < end; ++s) {
        const RayTri& t = tris_[order_[s]];
        for (uint32_t a = 0; a < 3; ++a) {
            const float v0 = component(t.v0, a);
            const float v1 = v0 + component(t.e1, a);
            const float v2 = v0 + component(t.e2, a);
            const float lo = __builtin_fminf(v0, __builtin_fminf(v1, v2));
            const float hi = __builtin_fmaxf(v0, __builtin_fmaxf(v1, v2));
            node.lo[a] = __builtin_fminf(node.lo[a], lo);
            node.hi[a] = __builtin_fmaxf(node.hi[a], hi);
            const float centroid = (v0 + v1 + v2) / 3.0f;
            clo[a] = __builtin_fminf(clo[a], centroid);
            chi[a] = __builtin_fmaxf(chi[a], centroid);
        }
    }

    const uint32_t index = nodes_.size();
    const uint32_t count = end - begin;
    if (count <= kLeafTriangles) {
        node.first = begin;
        node.count = count;
        return nodes_.push(node);
    }

    uint32_t axis = 0;
    for (uint32_t a = 1; a < 3; ++a)
        if (chi[a] - clo[a] > chi[axis] - clo[axis]) axis = a;
    const double scale = chi[axis] > clo[axis] ? 4294967000.0 / double(chi[axis] - clo[axis]) : 0.0;
    for (uint32_t s = begin; s < end; ++s) {
        const RayTri& t = tris_[order_[s]];
        const float centroid = component(t.v0, axis) + (component(t.e1, axis) + component(t.e2, axis)) / 3.0f;
        double q = double(centroid - clo[axis]) * scale;
        q = q > 0.0 ? (q < 4294967000.0 ? q : 4294967000.0) : 0.0;
        keys[s - begin] = (uint64_t(uint32_t(q)) << 32) | order_[s];
    }
    sort_u64(keys.data(), count);
    for (uint32_t s = begin; s < end; ++s) order_[s] = uint32_t(keys[s - begin]);

    if (!nodes_.push(node)) return false;
    const uint32_t mid = begin + count / 2;
    if (!split(begin, mid, keys)) return false;
    nodes_[index].first = nodes_.size();
    return split(mid, end, keys);
}

RayHit RayMesh::trace(const ages_vec3& origin, const ages_vec3& direction, float t_near, uint32_t skip) const
{
    RayHit hit = {__builtin_inff(), kNoTriangle};
    if (nodes_.empty()) return hit;
    float inv[3];
    for (uint32_t a = 0; a < 3; ++a) {
        const float d = component(direction, a);
        inv[a] = 1.0f / (__builtin_fabsf(d) > 1e-12f ? d : (d < 0.0f ? -1e-12f : 1e-12f));
    }

    uint32_t stack[64];
    uint32_t top = 0;
    stack[top++] = 0;
    while (top) {
        const uint32_t index = stack[--top];
        const Node& node = nodes_[index];
        float enter = t_near, leave = hit.t;
        for (uint32_t a = 0; a < 3; ++a) {
            float x = (node.lo[a] - component(origin, a)) * inv[a];
            float y = (node.hi[a] - component(origin, a)) * inv[a];
            if (x > y) {
                const float s = x;
                x = y;
                y = s;
            }
            enter = x > enter ? x : enter;
            leave = y * 1.0000004f < leave ? y * 1.0000004f : leave;
        }
        if (enter > leave) continue;

        if (!node.count) {
            if (top + 2 <= 64) {
                stack[top++] = node.first;
                stack[top++] = index + 1;
            }
            continue;
        }
        for (uint32_t s = node.first; s < node.first + node.count; ++s) {
            const uint32_t i = order_[s];
            if (i == skip) continue;
            const RayTri& t = tris_[i];
            // Moller-Trumbore, both sides.
            const ages_vec3 p = dmath::cross(direction, t.e2);
            const float det = dmath::dot(t.e1, p);
            if (det == 0.0f) continue;
            const float inv_det = 1.0f / det;
            const ages_vec3 from = dmath::sub(origin, t.v0);
            const float u = dmath::dot(from, p) * inv_det;
            if (u < 0.0f || u > 1.0f) continue;
            const ages_vec3 q = dmath::cross(from, t.e1);
            const float v = dmath::dot(direction, q) * inv_det;
            if (v < 0.0f || u + v > 1.0f) continue;
            const float distance = dmath::dot(t.e2, q) * inv_det;
            if (distance < t_near || distance > hit.t) continue;
            // Ties go to the lower index, whatever the tree order.
            if (distance == hit.t && i > hit.triangle) continue;
            hit.t = distance;
            hit.triangle = i;
        }
    }
    return hit;
}

}  // namespace gi
}  // namespace ages
