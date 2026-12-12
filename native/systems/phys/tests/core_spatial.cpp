// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Spatial partition against brute force through random inserts, updates, removes and
// time-sliced rebuilds.

#include <math.h>
#include <string.h>

#include "ages/phys/spatial.hpp"
#include "core_common.hpp"
#include "tests/test_support.hpp"

using namespace ages::phys;
using test::Rng;

namespace {

constexpr uint32_t kSlots = 600;

struct Object {
    AABB3 bounds;
    SpatialHandle handle;
    SpatialCategory category;
    bool live;
};

struct Seen {
    uint8_t hit[kSlots];
    uint32_t count;
    const Object* objects;
};
VisitResult on_overlap(void* user, uint64_t data, const AABB3& bounds)
{
    Seen& s = *static_cast<Seen*>(user);
    const uint32_t i = uint32_t(data - 1000);
    EXPECT(i < kSlots && !s.hit[i], "entry %u reported twice", i);
    if (i < kSlots) {
        s.hit[i] = 1;
        ++s.count;
        EXPECT((bounds.min - s.objects[i].bounds.min).size() == 0 && (bounds.max - s.objects[i].bounds.max).size() == 0,
               "stale bounds for %u", i);
    }
    return VisitResult::Continue;
}
VisitResult on_cast(void* user, uint64_t data, const AABB3& bounds, Real*)
{
    return on_overlap(user, data, bounds);
}

struct Closest {
    Vec3 start, dir;
    Real half, time;
    uint64_t data;
};
// Slab test written here, not the library's.
bool slab(const AABB3& b, const Vec3& half, const Vec3& start, const Vec3& dir, Real length, Real& out)
{
    Real lo = 0, hi = length;
    for (int a = 0; a < 3; ++a) {
        const Real mn = b.min[a] - half[a], mx = b.max[a] + half[a];
        if (fabs(dir[a]) < 1e-12) {
            if (start[a] < mn || start[a] > mx) return false;
            continue;
        }
        Real t0 = (mn - start[a]) / dir[a], t1 = (mx - start[a]) / dir[a];
        if (t0 > t1) {
            const Real t = t0;
            t0 = t1;
            t1 = t;
        }
        lo = t0 > lo ? t0 : lo;
        hi = t1 < hi ? t1 : hi;
    }
    out = lo;
    return lo <= hi;
}
VisitResult on_closest(void* user, uint64_t data, const AABB3& bounds, Real* length)
{
    Closest& c = *static_cast<Closest*>(user);
    Real t;
    if (!slab(bounds, Vec3(c.half, c.half, c.half), c.start, c.dir, *length, t)) return VisitResult::Continue;
    if (t < c.time || (t == c.time && data < c.data)) {
        c.time = t;
        c.data = data;
        *length = t;
    }
    return VisitResult::Continue;
}

AABB3 random_bounds(Rng& rng)
{
    const Vec3 c = rng.vec(-500, 500);
    const Real big = rng.below(20) == 0 ? 200 : 30;
    const Vec3 h = rng.vec(1, big);
    return AABB3{c - h, c + h};
}

void check_queries(Rng& rng, const SpatialPartition& tree, const Object* objects, int step)
{
    const uint8_t mask = uint8_t(rng.below(8));
    const AABB3 box = random_bounds(rng);
    Seen seen = {{}, 0, objects};
    OverlapVisitor visitor = {&seen, on_overlap};
    tree.overlap(box, visitor, mask);
    for (uint32_t i = 0; i < kSlots; ++i) {
        const Object& o = objects[i];
        const bool expect = o.live && (mask & (1u << uint32_t(o.category))) && o.bounds.intersects(box);
        EXPECT(seen.hit[i] == expect, "step %d: overlap of %u is %d", step, i, int(seen.hit[i]));
    }

    const Vec3 start = rng.vec(-700, 700), dir = rng.direction();
    const Real length = rng.range(0, 1500);
    const Vec3 half = (step & 1) ? Vec3() : rng.vec(0, 40);
    Seen cast = {{}, 0, objects};
    if (step & 1) {
        RaycastVisitor v = {&cast, on_cast};
        tree.raycast(start, dir, length, v, mask);
    } else {
        SweepVisitor v = {&cast, on_cast};
        tree.sweep(start, dir, length, half, v, mask);
    }
    for (uint32_t i = 0; i < kSlots; ++i) {
        const Object& o = objects[i];
        Real t;
        const bool expect = o.live && (mask & (1u << uint32_t(o.category))) &&
                            slab(o.bounds, half, start, dir, length, t);
        EXPECT(cast.hit[i] == expect, "step %d: cast of %u is %d", step, i, int(cast.hit[i]));
    }

    // Closest hit with a visitor that shortens the ray.
    Closest closest = {start, dir, 0, 1e300, 0};
    RaycastVisitor v = {&closest, on_closest};
    tree.raycast(start, dir, length, v, mask);
    Real best = 1e300;
    uint64_t who = 0;
    for (uint32_t i = 0; i < kSlots; ++i) {
        const Object& o = objects[i];
        Real t;
        if (!o.live || !(mask & (1u << uint32_t(o.category))) || !slab(o.bounds, Vec3(), start, dir, length, t)) continue;
        if (t < best) {
            best = t;
            who = 1000 + i;
        }
    }
    // Entries that tie at the same distance may be pruned by the clipped ray.
    EXPECT(who == 0 ? closest.data == 0 : fabs(closest.time - best) < 1e-9, "step %d: closest %g, expected %g", step,
           closest.time, best);
}

// Brute-force pairs in (lo, hi) order.
uint64_t brute_pairs(const Object* objects, uint64_t* out)
{
    uint64_t n = 0;
    for (uint32_t i = 0; i < kSlots; ++i) {
        for (uint32_t j = i + 1; j < kSlots; ++j) {
            const Object &a = objects[i], &b = objects[j];
            if (!a.live || !b.live || a.category == SpatialCategory::QueryOnly || b.category == SpatialCategory::QueryOnly) {
                continue;
            }
            if (a.category != SpatialCategory::Dynamic && b.category != SpatialCategory::Dynamic) continue;
            if (!a.bounds.intersects(b.bounds)) continue;
            out[2 * n] = 1000 + i;
            out[2 * n + 1] = 1000 + j;
            ++n;
        }
    }
    return n;
}

constexpr uint64_t kMaxPairs = 40000;
uint64_t g_expected[2 * kMaxPairs], g_pairs[2 * kMaxPairs];

void check_pairs(const SpatialPartition& tree, const Object* objects, int step)
{
    const uint64_t n = brute_pairs(objects, g_expected);
    EXPECT(n < kMaxPairs, "too many pairs");
    const uint64_t got = tree.collect_pairs(g_pairs, kMaxPairs, nullptr, 0);
    EXPECT(got == n, "step %d: %llu pairs, expected %llu", step, (unsigned long long)got, (unsigned long long)n);
    EXPECT(got != n || memcmp(g_pairs, g_expected, size_t(n) * 16) == 0, "step %d: pair list differs", step);
    // A short buffer gets the first pairs of the same order.
    const uint64_t some = n / 3;
    memset(g_pairs, 0, size_t(n) * 16);
    EXPECT(tree.collect_pairs(g_pairs, some, nullptr, 0) == n, "step %d: short total", step);
    EXPECT(memcmp(g_pairs, g_expected, size_t(some) * 16) == 0, "step %d: short prefix differs", step);
    EXPECT(n == 0 || g_pairs[2 * some] == 0, "step %d: wrote past the capacity", step);
}

void run(uint32_t budget, Real fat)
{
    TestHost host;
    static Object objects[kSlots];
    memset(static_cast<void*>(objects), 0, sizeof objects);
    {
        Rng rng;
        SpatialPartition tree;
        SpatialPartitionConfig config;
        config.static_rebuild_budget = budget;
        config.dynamic_fat_margin = fat;
        EXPECT(tree.init(&host.api, config), "init");
        for (int step = 0; step < 10000; ++step) {
            const uint32_t i = rng.below(kSlots);
            Object& o = objects[i];
            if (!o.live) {
                o.bounds = random_bounds(rng);
                o.category = SpatialCategory(rng.below(3));
                o.live = true;
                tree.insert(1000 + i, o.bounds, o.category, o.handle);
                EXPECT(o.handle.index != 0xFFFFFFFFu, "insert failed");
            } else if (rng.below(4) == 0) {
                tree.remove(o.handle);
                o.live = false;
            } else {
                if (rng.below(2) == 0) {   // a small move
                    const Vec3 d = rng.vec(-3, 3);
                    o.bounds.min += d;
                    o.bounds.max += d;
                } else {
                    o.bounds = random_bounds(rng);
                }
                if (rng.below(10) == 0) o.category = SpatialCategory(rng.below(3));
                tree.update(1000 + i, o.bounds, o.category, o.handle);
            }
            if (step % 7 == 0) tree.tick();
            if (step % 10 == 0) check_queries(rng, tree, objects, step);
            if (step % 500 == 499) check_pairs(tree, objects, step);
        }
        for (int i = 0; i < 100; ++i) tree.tick();
        for (int i = 0; i < 200; ++i) check_queries(rng, tree, objects, 10000 + i);
        check_pairs(tree, objects, 10000);

        // The same entries inserted in the opposite order give the same pair list.
        SpatialPartition other;
        EXPECT(other.init(&host.api, config), "init");
        for (uint32_t i = kSlots; i-- > 0;) {
            if (!objects[i].live) continue;
            SpatialHandle h;
            other.insert(1000 + i, objects[i].bounds, objects[i].category, h);
        }
        other.tick();
        const uint64_t a = tree.collect_pairs(g_pairs, kMaxPairs, nullptr, 0);
        const uint64_t b = other.collect_pairs(g_expected, kMaxPairs, nullptr, 0);
        EXPECT(a == b && a > 0 && memcmp(g_pairs, g_expected, size_t(a) * 16) == 0, "insert order changes the pairs");
        other.shutdown();

        // Every allocation failure leaves a usable tree.
        for (long fail = 0; fail < 12; ++fail) {
            SpatialPartition small;
            host.fail_after = fail;
            if (small.init(&host.api, config)) {
                SpatialHandle handles[64];
                for (uint32_t i = 0; i < 64; ++i) {
                    small.insert(i, random_bounds(rng), SpatialCategory(i % 3), handles[i]);
                }
                small.tick();
                for (uint32_t i = 0; i < 64; ++i) small.update(i, random_bounds(rng), SpatialCategory(i % 3), handles[i]);
                for (uint32_t i = 0; i < 64; ++i) small.remove(handles[i]);
                small.shutdown();
            }
            host.fail_after = -1;
        }
        tree.shutdown();
    }
    EXPECT(host.live == 0, "%ld allocations leaked", host.live);
}

// Pairs the sort-and-sweep path hands to its fallbacks: user data above 32 bits (the
// tree walk) and bounds with a NaN (checked against every entry).
void edge_pairs()
{
    TestHost host;
    Rng rng;
    for (int variant = 0; variant < 2; ++variant) {
        SpatialPartition tree;
        EXPECT(tree.init(&host.api, SpatialPartitionConfig()), "init");
        constexpr uint32_t kCount = 200;
        static AABB3 bounds[kCount];
        static SpatialCategory category[kCount];
        SpatialHandle handles[kCount];
        const uint64_t base = variant == 0 ? (uint64_t(1) << 40) : 1000;
        for (uint32_t i = 0; i < kCount; ++i) {
            bounds[i] = random_bounds(rng);
            category[i] = i % 5 == 0 ? SpatialCategory::Static : SpatialCategory::Dynamic;
            // Dynamic only: the static tree walk is unchanged and has no NaN handling.
            if (variant == 1 && i % 37 == 3 && category[i] == SpatialCategory::Dynamic) bounds[i].min.x = Real(NAN);
            tree.insert(base + i, bounds[i], category[i], handles[i]);
        }
        uint64_t n = 0;
        for (uint32_t i = 0; i < kCount; ++i)
            for (uint32_t j = i + 1; j < kCount; ++j) {
                if (category[i] != SpatialCategory::Dynamic && category[j] != SpatialCategory::Dynamic) continue;
                if (!bounds[i].intersects(bounds[j])) continue;
                g_expected[2 * n] = base + i;
                g_expected[2 * n + 1] = base + j;
                ++n;
            }
        const uint64_t got = tree.collect_pairs(g_pairs, kMaxPairs, nullptr, 0);
        EXPECT(got == n && n > 0 && memcmp(g_pairs, g_expected, size_t(n) * 16) == 0,
               "edge pairs variant %d: %llu pairs, expected %llu", variant, (unsigned long long)got,
               (unsigned long long)n);
        tree.shutdown();
    }
    EXPECT(host.live == 0, "%ld allocations leaked", host.live);
}

}  // namespace

int main()
{
    run(0, 0);
    run(16, 5);
    edge_pairs();
    return test::finish("ages_phys_core_spatial");
}
