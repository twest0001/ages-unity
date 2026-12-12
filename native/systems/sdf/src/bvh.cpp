// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "bvh.hpp"

#include "ages/core/dmath.hpp"

namespace ages::sdf {
namespace {

constexpr uint32_t kStack = 64;  // median splits: depth <= log2(items) + 1

float centre(const Aabb& b, int axis) { return b.min[axis] + b.max[axis]; }

// Quickselect so that order[k] splits [first, last) by centre on `axis`. Ties
// break on the item index, so the result is deterministic.
void select(const Aabb* items, uint32_t* order, uint32_t first, uint32_t last, uint32_t k, int axis)
{
    const auto less = [&](uint32_t x, uint32_t y) {
        const float cx = centre(items[x], axis), cy = centre(items[y], axis);
        return cx < cy || (cx == cy && x < y);
    };
    const auto swap = [&](uint32_t i, uint32_t j) {
        const uint32_t t = order[i];
        order[i] = order[j];
        order[j] = t;
    };
    uint32_t lo = first, hi = last - 1;
    while (lo < hi) {
        swap(lo + (hi - lo) / 2, hi);
        const uint32_t pivot = order[hi];
        uint32_t store = lo;
        for (uint32_t i = lo; i < hi; ++i)
            if (less(order[i], pivot)) swap(i, store++);
        swap(store, hi);
        if (store == k) return;
        if (store < k) lo = store + 1;
        else hi = store - 1;
    }
}

float dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// Closest point on a triangle by Voronoi regions; returns the squared distance.
float point_triangle_sq(const float p[3], const Triangle& t)
{
    const ages_vec3 point{p[0], p[1], p[2]};
    const ages_vec3 ab = dmath::sub(t.b, t.a), ac = dmath::sub(t.c, t.a), ap = dmath::sub(point, t.a);
    const float d1 = dmath::dot(ab, ap), d2 = dmath::dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f) return dmath::length_sq(ap);
    const ages_vec3 bp = dmath::sub(point, t.b);
    const float d3 = dmath::dot(ab, bp), d4 = dmath::dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) return dmath::length_sq(bp);
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
        return dmath::length_sq(dmath::sub(ap, dmath::scale(ab, d1 / (d1 - d3))));
    const ages_vec3 cp = dmath::sub(point, t.c);
    const float d5 = dmath::dot(ab, cp), d6 = dmath::dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) return dmath::length_sq(cp);
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
        return dmath::length_sq(dmath::sub(ap, dmath::scale(ac, d2 / (d2 - d6))));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return dmath::length_sq(dmath::sub(bp, dmath::scale(dmath::sub(t.c, t.b), w)));
    }
    const float sum = va + vb + vc;
    if (!(sum != 0.0f)) return dmath::length_sq(ap);
    const float denom = 1.0f / sum;
    return dmath::length_sq(dmath::sub(ap, dmath::add(dmath::scale(ab, vb * denom), dmath::scale(ac, vc * denom))));
}

}  // namespace

float box_distance_sq(const Aabb& box, const float point[3])
{
    float sq = 0.0f;
    for (int a = 0; a < 3; ++a) {
        const float d = point[a] < box.min[a] ? box.min[a] - point[a] : point[a] > box.max[a] ? point[a] - box.max[a] : 0.0f;
        sq += d * d;
    }
    return sq;
}

bool tree_build(Host host, const Aabb* items, uint32_t count, uint32_t leaf_size, Array<TreeNode>& nodes,
                Array<uint32_t>& order)
{
    nodes.clear();
    order.clear();
    if (count == 0) return true;
    (void)host;
    if (!order.resize(count) || !nodes.reserve(count * 2u)) return false;
    for (uint32_t i = 0; i < count; ++i) order[i] = i;

    struct Range {
        uint32_t node, first, last;
    };
    Range stack[kStack];
    uint32_t top = 0;
    if (!nodes.resize(1)) return false;
    stack[top++] = Range{0, 0, count};
    while (top) {
        const Range r = stack[--top];
        Aabb box = items[order[r.first]];
        float cmin[3], cmax[3];
        for (int a = 0; a < 3; ++a) cmin[a] = cmax[a] = centre(box, a);
        for (uint32_t i = r.first + 1; i < r.last; ++i) {
            const Aabb& b = items[order[i]];
            for (int a = 0; a < 3; ++a) {
                if (b.min[a] < box.min[a]) box.min[a] = b.min[a];
                if (b.max[a] > box.max[a]) box.max[a] = b.max[a];
                const float c = centre(b, a);
                if (c < cmin[a]) cmin[a] = c;
                if (c > cmax[a]) cmax[a] = c;
            }
        }
        nodes[r.node].box = box;
        const uint32_t n = r.last - r.first;
        if (n <= leaf_size || top + 2 > kStack) {
            nodes[r.node].first = r.first;
            nodes[r.node].count = n;
            continue;
        }
        int axis = 0;
        if (cmax[1] - cmin[1] > cmax[axis] - cmin[axis]) axis = 1;
        if (cmax[2] - cmin[2] > cmax[axis] - cmin[axis]) axis = 2;
        const uint32_t mid = r.first + n / 2;
        select(items, order.data(), r.first, r.last, mid, axis);
        const uint32_t child = nodes.size();
        if (!nodes.resize(child + 2)) return false;
        nodes[r.node].first = child;
        nodes[r.node].count = 0;
        stack[top++] = Range{child + 1, mid, r.last};
        stack[top++] = Range{child, r.first, mid};
    }
    return true;
}

bool triangle_bvh_build(Host host, const Triangle* triangles, uint32_t count, TriangleBvh& out)
{
    out.nodes.init(host, AGES_MEM_TEMP);
    out.triangles.init(host, AGES_MEM_TEMP);
    Array<Aabb> boxes(host, AGES_MEM_TEMP);
    Array<uint32_t> order(host, AGES_MEM_TEMP);
    if (!boxes.resize(count)) return false;
    for (uint32_t i = 0; i < count; ++i) {
        const Triangle& t = triangles[i];
        const float va[3] = {t.a.x, t.a.y, t.a.z}, vb[3] = {t.b.x, t.b.y, t.b.z}, vc[3] = {t.c.x, t.c.y, t.c.z};
        for (int a = 0; a < 3; ++a) {
            float lo = va[a], hi = va[a];
            if (vb[a] < lo) lo = vb[a];
            if (vc[a] < lo) lo = vc[a];
            if (vb[a] > hi) hi = vb[a];
            if (vc[a] > hi) hi = vc[a];
            boxes[i].min[a] = lo;
            boxes[i].max[a] = hi;
        }
    }
    if (!tree_build(host, boxes.data(), count, 4, out.nodes, order)) return false;
    if (!out.triangles.resize(count)) return false;
    for (uint32_t i = 0; i < count; ++i) out.triangles[i] = triangles[order[i]];
    return true;
}

float triangle_closest_sq(const TriangleBvh& bvh, const float point[3], float max_sq)
{
    float best = max_sq * 1.000001f + 1e-20f;
    const float none = best;
    if (bvh.nodes.empty()) return none;
    uint32_t stack[kStack];
    uint32_t top = 0;
    stack[top++] = 0;
    while (top) {
        const TreeNode& n = bvh.nodes[stack[--top]];
        if (box_distance_sq(n.box, point) >= best) continue;
        if (n.count) {
            for (uint32_t i = n.first; i < n.first + n.count; ++i) {
                const float d = point_triangle_sq(point, bvh.triangles[i]);
                if (d < best) best = d;
            }
        } else if (top + 2 <= kStack) {
            // Nearer child last, so it is popped first.
            const float d0 = box_distance_sq(bvh.nodes[n.first].box, point);
            const float d1 = box_distance_sq(bvh.nodes[n.first + 1].box, point);
            stack[top++] = d0 <= d1 ? n.first + 1 : n.first;
            stack[top++] = d0 <= d1 ? n.first : n.first + 1;
        }
    }
    return best;
}

bool triangle_first_hit(const TriangleBvh& bvh, const float origin[3], const float dir[3], bool* out_back_face,
                        bool* out_two_sided)
{
    float best = 1.0f;
    bool found = false;
    if (bvh.nodes.empty()) return false;
    float inv[3];
    for (int a = 0; a < 3; ++a) inv[a] = 1.0f / (__builtin_fabsf(dir[a]) > 1e-30f ? dir[a] : 1e-30f);
    uint32_t stack[kStack];
    uint32_t top = 0;
    stack[top++] = 0;
    while (top) {
        const TreeNode& n = bvh.nodes[stack[--top]];
        float t0 = 0.0f, t1 = best;
        for (int a = 0; a < 3; ++a) {
            float near_t = (n.box.min[a] - origin[a]) * inv[a];
            float far_t = (n.box.max[a] - origin[a]) * inv[a];
            if (near_t > far_t) {
                const float s = near_t;
                near_t = far_t;
                far_t = s;
            }
            if (near_t > t0) t0 = near_t;
            if (far_t < t1) t1 = far_t;
        }
        if (t0 > t1 * 1.00001f + 1e-6f) continue;
        if (!n.count) {
            if (top + 2 <= kStack) {
                stack[top++] = n.first;
                stack[top++] = n.first + 1;
            }
            continue;
        }
        for (uint32_t i = n.first; i < n.first + n.count; ++i) {
            // Moller-Trumbore, with a small tolerance so shared edges are not missed.
            const Triangle& tri = bvh.triangles[i];
            const ages_vec3 e1v = dmath::sub(tri.b, tri.a), e2v = dmath::sub(tri.c, tri.a);
            const float e1[3] = {e1v.x, e1v.y, e1v.z}, e2[3] = {e2v.x, e2v.y, e2v.z};
            const float p[3] = {dir[1] * e2[2] - dir[2] * e2[1], dir[2] * e2[0] - dir[0] * e2[2],
                                dir[0] * e2[1] - dir[1] * e2[0]};
            const float det = dot3(e1, p);
            if (det == 0.0f) continue;
            const float inv_det = 1.0f / det;
            const float s[3] = {origin[0] - tri.a.x, origin[1] - tri.a.y, origin[2] - tri.a.z};
            const float u = dot3(s, p) * inv_det;
            if (u < -1e-6f || u > 1.000001f) continue;
            const float q[3] = {s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0]};
            const float v = dot3(dir, q) * inv_det;
            if (v < -1e-6f || u + v > 1.000001f) continue;
            const float t = dot3(e2, q) * inv_det;
            if (t < 0.0f || t > best) continue;
            best = t;
            found = true;
            const ages_vec3 normal = dmath::cross(e1v, e2v);
            *out_back_face = normal.x * dir[0] + normal.y * dir[1] + normal.z * dir[2] > 0.0f;
            *out_two_sided = tri.two_sided != 0;
        }
    }
    return found;
}

}  // namespace ages::sdf
