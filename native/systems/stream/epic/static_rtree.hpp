// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Core/Public/Math/StaticSpatialIndex.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Static (build once) R-tree with sphere and cone queries.
// Changes: ages_core containers on the host allocator; flat node array and an
// explicit stack in place of recursive node variants; float; angles in radians;
// the Hilbert sort runs on coordinates relative to the sort bounds, with a
// caller-chosen bucket size and the element index as tie break; sphere queries
// can ignore the third axis. Box queries and the plain list are not ported.
#ifndef AGES_STREAM_EPIC_STATIC_RTREE_HPP
#define AGES_STREAM_EPIC_STATIC_RTREE_HPP

#include <math.h>

#include <algorithm>

#include "ages/core/array.hpp"
#include "ages/core/dmath.hpp"

namespace ages {
namespace stream {

template <int Dim>
struct IndexBox {
    float min[Dim];
    float max[Dim];
};

// `axes` limits the test to the first `axes` axes.
template <int Dim>
inline bool sphere_intersects_box(const float center[Dim], float radius_sq, const IndexBox<Dim>& box, int axes = Dim)
{
    float d = 0.0f;
    for (int i = 0; i < axes; ++i) {
        const float c = center[i];
        const float p = c < box.min[i] ? box.min[i] : c > box.max[i] ? box.max[i] : c;
        d += (p - c) * (p - c);
    }
    return d <= radius_sq;
}

struct ConeQuery {
    float radius_sq;
    float angle;  // full angle, radians
    float sin_half;
    float cos_half;
};

inline ConeQuery make_cone(float radius, float angle)
{
    ConeQuery c = {radius * radius, angle, 0.0f, 0.0f};
    dmath::sincos(angle * 0.5f, &c.sin_half, &c.cos_half);
    return c;
}

inline bool cone_intersects_box(const float center[2], const float axis[2], const ConeQuery& cone,
                                const IndexBox<2>& box)
{
    if (!sphere_intersects_box<2>(center, cone.radius_sq, box)) return false;

    const float xs[4] = {box.min[0], box.max[0], box.max[0], box.min[0]};
    const float ys[4] = {box.min[1], box.min[1], box.max[1], box.max[1]};
    float sines[4], cosines[4];
    for (int i = 0; i < 4; ++i) {
        float u = xs[i] - center[0], v = ys[i] - center[1];
        const float len_sq = u * u + v * v;
        const float inv = len_sq > 1e-16f ? 1.0f / dmath::sqrt(len_sq) : 0.0f;
        u *= inv;
        v *= inv;
        sines[i] = axis[0] * v - axis[1] * u;
        cosines[i] = axis[0] * u + axis[1] * v;
    }
    if (cone.angle <= dmath::kPi) {
        const float s = cone.sin_half;
        if (sines[0] < -s && sines[1] < -s && sines[2] < -s && sines[3] < -s) return false;
        if (sines[0] > s && sines[1] > s && sines[2] > s && sines[3] > s) return false;
        if (cosines[0] < 0 && cosines[1] < 0 && cosines[2] < 0 && cosines[3] < 0) return false;
        return true;
    }
    if (cosines[0] >= 0 || cosines[1] >= 0 || cosines[2] >= 0 || cosines[3] >= 0) return true;
    const float s = dmath::sin((dmath::kTwoPi - cone.angle) * 0.5f);
    bool inside = true;
    for (int i = 0; i < 4; ++i) inside = inside && -sines[i] > -s && -sines[i] < s;
    return !inside;
}

// Conservative cone test against the box's bounding sphere.
inline bool cone_intersects_box(const float center[3], const float axis[3], const ConeQuery& cone,
                                const IndexBox<3>& box)
{
    if (!sphere_intersects_box<3>(center, cone.radius_sq, box)) return false;

    float extent_sq = 0.0f, box_center[3];
    for (int i = 0; i < 3; ++i) {
        const float e = (box.max[i] - box.min[i]) * 0.5f;
        extent_sq += e * e;
        box_center[i] = box.min[i] + e;
    }
    const float back = dmath::sqrt(extent_sq) / cone.sin_half;
    float d_sq = 0.0f, e = 0.0f;
    for (int i = 0; i < 3; ++i) {
        const float d = box_center[i] - (center[i] - back * axis[i]);
        d_sq += d * d;
        e += axis[i] * d;
    }
    if (!(e > 0.0f && e * e >= d_sq * cone.cos_half * cone.cos_half)) return false;
    d_sq = 0.0f;
    e = 0.0f;
    for (int i = 0; i < 3; ++i) {
        const float d = box_center[i] - center[i];
        d_sq += d * d;
        e -= axis[i] * d;
    }
    if (e > 0.0f && e * e >= d_sq * cone.sin_half * cone.sin_half) return d_sq <= extent_sq;
    return true;
}

template <int Dim>
class StaticRTree {
public:
    using Box = IndexBox<Dim>;
    static constexpr uint32_t kLeafSize = 64;
    static constexpr uint32_t kNodeSize = 16;

    void init(Host host)
    {
        host_ = host;
        boxes_.init(host, AGES_MEM_ASSET);
        values_.init(host, AGES_MEM_ASSET);
        nodes_.init(host, AGES_MEM_ASSET);
    }

    uint32_t size() const { return values_.size(); }

    // Replaces the contents. `sort_bucket` is the edge of one Hilbert bucket.
    bool build(const Box* boxes, const uint32_t* values, uint32_t count, float sort_bucket)
    {
        boxes_.clear();
        values_.clear();
        nodes_.clear();
        if (count == 0) return true;
        if (!boxes_.resize(count) || !values_.resize(count)) return false;

        // Sort elements to maximize cache coherency during queries.
        float lo[2] = {0, 0}, hi[2] = {0, 0};
        for (uint32_t i = 0; i < count; ++i) {
            for (int a = 0; a < 2; ++a) {
                const float c = boxes[i].min[a] * 0.5f + boxes[i].max[a] * 0.5f;
                if (i == 0 || c < lo[a]) lo[a] = c;
                if (i == 0 || c > hi[a]) hi[a] = c;
            }
        }
        float extent = hi[0] - lo[0] > hi[1] - lo[1] ? hi[0] - lo[0] : hi[1] - lo[1];
        float bucket = sort_bucket > 0.0f ? sort_bucket : 1.0f;
        uint32_t order = 1;
        for (;;) {
            const float buckets = extent / bucket;
            if (!(buckets < 16384.0f)) {
                bucket *= 2.0f;
                if (!(bucket < 1e37f)) break;
                continue;
            }
            while ((1u << (order - 1)) < uint32_t(buckets) + 1u && order < 15) ++order;
            break;
        }

        struct Key {
            uint32_t code;
            uint32_t index;
        };
        Array<Key> keys(host_, AGES_MEM_TEMP);
        if (!keys.resize(count)) return false;
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t p[2];
            for (int a = 0; a < 2; ++a) {
                const float q = ((boxes[i].min[a] * 0.5f + boxes[i].max[a] * 0.5f) - lo[a]) / bucket;
                p[a] = q > 0.0f && q < 32767.0f ? uint32_t(q) : 0u;
            }
            keys[i].code = hilbert(p[0], p[1], order);
            keys[i].index = i;
        }
        std::sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) {
            return a.code != b.code ? a.code < b.code : a.index < b.index;
        });
        for (uint32_t i = 0; i < count; ++i) {
            boxes_[i] = boxes[keys[i].index];
            values_[i] = values[keys[i].index];
        }

        // Build leaves, then nodes level by level; the root is the last node.
        for (uint32_t first = 0; first < count; first += kLeafSize) {
            Node n = {};
            n.first = first;
            n.count = count - first < kLeafSize ? count - first : kLeafSize;
            n.leaf = 1;
            n.box = boxes_[first];
            for (uint32_t i = 1; i < n.count; ++i) grow(n.box, boxes_[first + i]);
            if (!nodes_.push(n)) return false;
        }
        uint32_t level_first = 0, level_count = nodes_.size();
        while (level_count > 1) {
            const uint32_t next_first = nodes_.size();
            for (uint32_t i = 0; i < level_count; i += kNodeSize) {
                Node n = {};
                n.first = level_first + i;
                n.count = level_count - i < kNodeSize ? level_count - i : kNodeSize;
                n.box = nodes_[n.first].box;
                for (uint32_t c = 1; c < n.count; ++c) grow(n.box, nodes_[n.first + c].box);
                if (!nodes_.push(n)) return false;
            }
            level_first = next_first;
            level_count = nodes_.size() - next_first;
        }
        return true;
    }

    // f(value) for every element whose box meets the sphere.
    template <class F>
    void for_each_in_sphere(const float center[Dim], float radius, F f, int axes = Dim) const
    {
        const float radius_sq = radius * radius;
        traverse([&](const Box& b) { return sphere_intersects_box<Dim>(center, radius_sq, b, axes); },
                 [&](const Box& b) { return sphere_intersects_box<Dim>(center, radius_sq, b, axes); }, f);
    }

    // Nodes are pruned by the sphere, elements by the cone.
    template <class F>
    void for_each_in_cone(const float center[Dim], const float axis[Dim], const ConeQuery& cone, F f) const
    {
        traverse([&](const Box& b) { return sphere_intersects_box<Dim>(center, cone.radius_sq, b); },
                 [&](const Box& b) { return cone_intersects_box(center, axis, cone, b); }, f);
    }

private:
    struct Node {
        Box box;
        uint32_t first;  // elements (leaf) or child nodes
        uint32_t count;
        uint32_t leaf;
    };

    static void grow(Box& a, const Box& b)
    {
        for (int i = 0; i < Dim; ++i) {
            if (b.min[i] < a.min[i]) a.min[i] = b.min[i];
            if (b.max[i] > a.max[i]) a.max[i] = b.max[i];
        }
    }

    static uint32_t hilbert(uint32_t x, uint32_t y, uint32_t order)
    {
        uint32_t result = 0, state = 0;
        for (int32_t i = int32_t(order) - 1; i >= 0; --i) {
            const uint32_t row = 4 * state | 2 * ((x >> i) & 1) | ((y >> i) & 1);
            result = (result << 2) | ((0x361e9cb4u >> 2 * row) & 3);
            state = (0x8fe65831u >> 2 * row) & 3;
        }
        return result;
    }

    template <class NodeTest, class BoxTest, class F>
    void traverse(NodeTest node_test, BoxTest box_test, F f) const
    {
        if (nodes_.empty()) return;
        uint32_t stack[kNodeSize * 8];  // 2^24 elements make at most 6 levels
        uint32_t top = 0;
        stack[top++] = nodes_.size() - 1;
        while (top) {
            const Node& n = nodes_[stack[--top]];
            if (n.leaf) {
                for (uint32_t i = n.first; i < n.first + n.count; ++i)
                    if (box_test(boxes_[i])) f(values_[i]);
            } else {
                for (uint32_t i = n.first; i < n.first + n.count; ++i)
                    if (node_test(nodes_[i].box)) stack[top++] = i;
            }
        }
    }

    Host host_;
    Array<Box> boxes_;
    Array<uint32_t> values_;
    Array<Node> nodes_;
};

}  // namespace stream
}  // namespace ages

#endif
