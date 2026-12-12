// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Fracture authoring, shared by builder.cpp and cook.cpp. A piece is a set of
// polygons bounding a convex solid; cutting is clipping by planes. Source meshes
// must therefore be convex (concave ones need geom's mesh cut, not wired yet).
// Only + - * / and sqrt are used, so results match between platforms.
#ifndef AGES_DESTRUCT_BUILDER_INTERNAL_HPP
#define AGES_DESTRUCT_BUILDER_INTERNAL_HPP

#include "ages/core/array.hpp"
#include "ages/core/handle_pool.hpp"
#include "builder_api.hpp"

namespace ages::destruct::build {

constexpr uint32_t kNone = AGES_DESTRUCT_INDEX_NONE;

struct D3 {
    double x, y, z;
};
inline D3 d3(const ages_vec3& v) { return {v.x, v.y, v.z}; } // AGES-AXIS-OK: conversion
inline ages_vec3 f3(const D3& v) { return {float(v.x), float(v.y), float(v.z)}; } // AGES-AXIS-OK: conversion
inline D3 add(D3 a, D3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; } // AGES-AXIS-OK: arithmetic
inline D3 sub(D3 a, D3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; } // AGES-AXIS-OK: arithmetic
inline D3 mul(D3 a, double s) { return {a.x * s, a.y * s, a.z * s}; } // AGES-AXIS-OK: arithmetic
inline double dot(D3 a, D3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; } // AGES-AXIS-OK: arithmetic
inline D3 cross(D3 a, D3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; } // AGES-AXIS-OK: arithmetic
inline double length(D3 a) { return __builtin_sqrt(dot(a, a)); }
inline D3 normalize(D3 a)
{
    const double l = length(a);
    return l > 0.0 ? mul(a, 1.0 / l) : D3{0.0, 0.0, 0.0};
}

// In-place heap sort: deterministic for a strict total order.
template <class T, class Less>
void sort(T* a, uint32_t n, Less less)
{
    const auto sift = [&](uint32_t root, uint32_t end) {
        while (root * 2 + 1 < end) {
            uint32_t child = root * 2 + 1;
            if (child + 1 < end && less(a[child], a[child + 1])) ++child;
            if (!less(a[root], a[child])) return;
            const T t = a[root];
            a[root] = a[child];
            a[child] = t;
            root = child;
        }
    };
    for (uint32_t i = n / 2; i-- > 0;) sift(i, n);
    for (uint32_t end = n; end > 1; --end) {
        const T t = a[0];
        a[0] = a[end - 1];
        a[end - 1] = t;
        sift(0, end - 1);
    }
}

struct Vtx {
    D3 p;
    D3 n;
    double u, v;
};

struct Poly {
    uint32_t first;                  // into the vertex array
    uint32_t count;
    uint32_t material;
};

struct Piece {
    explicit Piece(Host h) : verts(h), polys(h) {}
    Array<Vtx> verts;
    Array<Poly> polys;
};

struct Node {
    uint32_t parent, first_child, last_child, next_sibling;
    uint32_t level, flags;
    uint32_t poly_first, poly_count; // empty for nodes made by clustering
};

struct Builder {
    explicit Builder(Host h) : host(h), verts(h), polys(h), nodes(h) {}
    Host host;
    Array<Vtx> verts;
    Array<Poly> polys;
    Array<Node> nodes;               // 0 = root; unlinked nodes stay behind
    D3 origin{0.0, 0.0, 0.0};        // centre of the source bounds
    double orientation = 1.0;        // +1: (b - a) x (c - a) points out of the solid
    double tolerance = 0.0;          // position tolerance
};

struct Builders {
    explicit Builders(Host h) : ids(h, AGES_DESTRUCT_MAX_BUILDERS) {}
    HandlePool ids;
    Builder* slots[AGES_DESTRUCT_MAX_BUILDERS] = {};
};

Builder* builder_of(const ages_plugin_ctx* ctx, ages_destruct_builder handle);

// Builder node indices in breadth-first order (children in list order).
bool breadth_first(const Builder& b, Array<uint32_t>* order);

// Signed volume, and first and second moments about `origin`, of closed polygons.
struct Moments {
    double volume;
    D3 first;
    D3 second;                       // integrals of x^2, y^2, z^2
};
Moments moments(const Builder& b, const Vtx* verts, const Poly* polys, uint32_t poly_count);

} // namespace ages::destruct::build

#endif
