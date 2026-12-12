// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Small helpers: hashing, double-precision vectors and boxes, a spin lock.
#ifndef AGES_PCG_UTIL_HPP
#define AGES_PCG_UTIL_HPP

#include <math.h>
#include <string.h>

#include "src/iface/pcg_iface.hpp"

namespace ages {
namespace pcg {

// ---- hashing -------------------------------------------------------------------
inline uint64_t mix64(uint64_t x)
{
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}
// Order-dependent streaming hash. Feed values and byte runs; never raw structs
// with padding.
struct Hasher {
    uint64_t h = 0x9E3779B97F4A7C15ull;
    void u64(uint64_t v) { h = mix64(h ^ v) + 0x9E3779B97F4A7C15ull; }
    void u32(uint32_t v) { u64(v); }
    void i32(int32_t v) { u64(uint32_t(v)); }
    void f64(double v)
    {
        uint64_t bits;
        memcpy(&bits, &v, 8);
        u64(bits);
    }
    void bytes(const void* data, uint64_t size)
    {
        const uint8_t* p = static_cast<const uint8_t*>(data);
        u64(size);
        for (; size >= 8; size -= 8, p += 8) {
            uint64_t v;
            memcpy(&v, p, 8);
            u64(v);
        }
        if (size) {
            uint64_t v = 0;
            memcpy(&v, p, size_t(size));
            u64(v);
        }
    }
    uint64_t value() const { return mix64(h); }
};
inline uint32_t crc_from(uint64_t h)  // nonzero 32-bit data CRC
{
    const uint32_t c = uint32_t(h) ^ uint32_t(h >> 32);
    return c ? c : 1u;
}

// ---- vectors and boxes -----------------------------------------------------------
using dvec3 = ages_pcg_dvec3;
using dbox = ages_pcg_dbox;
inline dvec3 v3(double x, double y, double z) { return dvec3{x, y, z}; }
inline dvec3 widen(ages_vec3 a) { return v3(a.x, a.y, a.z); }
inline dvec3 add(dvec3 a, dvec3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
inline dvec3 sub(dvec3 a, dvec3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
inline dvec3 mul(dvec3 a, dvec3 b) { return v3(a.x * b.x, a.y * b.y, a.z * b.z); }
inline dvec3 scale(dvec3 a, double s) { return v3(a.x * s, a.y * s, a.z * s); }
inline double dot(dvec3 a, dvec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline dvec3 cross(dvec3 a, dvec3 b)
{
    return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
inline double length(dvec3 a) { return __builtin_sqrt(dot(a, a)); }
inline dvec3 vmin(dvec3 a, dvec3 b) { return v3(a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.z < b.z ? a.z : b.z); }
inline dvec3 vmax(dvec3 a, dvec3 b) { return v3(a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y, a.z > b.z ? a.z : b.z); }
inline bool finite3(dvec3 a) { return __builtin_isfinite(a.x) && __builtin_isfinite(a.y) && __builtin_isfinite(a.z); }

inline dbox box_union(const dbox& a, const dbox& b)
{
    if (box_is_empty(a)) return b;
    if (box_is_empty(b)) return a;
    return dbox{vmin(a.min, b.min), vmax(a.max, b.max)};
}
inline dbox box_intersect(const dbox& a, const dbox& b) { return dbox{vmax(a.min, b.min), vmin(a.max, b.max)}; }
inline bool box_overlaps(const dbox& a, const dbox& b)  // touching counts
{
    return !box_is_empty(a) && !box_is_empty(b) && a.min.x <= b.max.x && a.max.x >= b.min.x && a.min.y <= b.max.y &&
           a.max.y >= b.min.y && a.min.z <= b.max.z && a.max.z >= b.min.z;
}
inline dbox box_grow(const dbox& a, double m)
{
    if (box_is_empty(a)) return a;
    return dbox{sub(a.min, v3(m, m, m)), add(a.max, v3(m, m, m))};
}
inline bool box_finite(const dbox& a) { return finite3(a.min) && finite3(a.max); }

// Rotate v by a unit quaternion.
inline dvec3 rotate(const ages_pcg_dquat& q, dvec3 v)
{
    const dvec3 u = v3(q.x, q.y, q.z);
    const dvec3 t = scale(cross(u, v), 2.0);
    return add(add(v, scale(t, q.w)), cross(u, t));
}
inline dvec3 transform_point(const ages_pcg_dtransform& t, dvec3 p) { return add(t.pos, rotate(t.rot, mul(t.scale, p))); }
// World AABB of a local box under a transform.
inline dbox transform_box(const ages_pcg_dtransform& t, const dbox& b)
{
    if (box_is_empty(b)) return b;
    const dvec3 center = transform_point(t, scale(add(b.min, b.max), 0.5));
    const dvec3 half = scale(sub(b.max, b.min), 0.5);
    dvec3 ext = v3(0, 0, 0);
    const double h[3] = {half.x * t.scale.x, half.y * t.scale.y, half.z * t.scale.z};
    for (int i = 0; i < 3; ++i) {
        dvec3 axis = v3(i == 0 ? h[0] : 0, i == 1 ? h[1] : 0, i == 2 ? h[2] : 0);
        axis = rotate(t.rot, axis);
        ext = add(ext, v3(fabs(axis.x), fabs(axis.y), fabs(axis.z)));
    }
    return dbox{sub(center, ext), add(center, ext)};
}
inline bool finite_transform(const ages_pcg_dtransform& t)
{
    return finite3(t.pos) && finite3(t.scale) && __builtin_isfinite(t.rot.x) && __builtin_isfinite(t.rot.y) &&
           __builtin_isfinite(t.rot.z) && __builtin_isfinite(t.rot.w);
}

// Heap sort by a strict total order (not stable), without the C or C++ libraries.
template <class T, class Less>
inline void sort_items(T* items, uint32_t count, Less less)
{
    const auto sift = [&](uint32_t at, uint32_t n) {
        for (;;) {
            uint32_t child = 2 * at + 1;
            if (child >= n) return;
            if (child + 1 < n && less(items[child], items[child + 1])) ++child;
            if (!less(items[at], items[child])) return;
            const T t = items[at];
            items[at] = items[child];
            items[child] = t;
            at = child;
        }
    };
    for (uint32_t i = count / 2; i-- > 0;) sift(i, count);
    for (uint32_t n = count; n-- > 1;) {
        const T t = items[0];
        items[0] = items[n];
        items[n] = t;
        sift(0, n);
    }
}

// ---- spin lock (no threads of our own, only protection from the host's) -----------
struct SpinGuard {
    uint32_t* lock;
    explicit SpinGuard(uint32_t* l) : lock(l)
    {
        while (__atomic_exchange_n(lock, 1u, __ATOMIC_ACQUIRE) != 0) {
        }
    }
    ~SpinGuard() { __atomic_store_n(lock, 0u, __ATOMIC_RELEASE); }
    SpinGuard(const SpinGuard&) = delete;
    SpinGuard& operator=(const SpinGuard&) = delete;
};

}  // namespace pcg
}  // namespace ages

#endif
