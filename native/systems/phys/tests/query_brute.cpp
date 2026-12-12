// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Acceptance 1: random rays, sweeps and overlaps through the batch front end match
// a brute-force pass over every shape, while bodies are inserted, moved, disabled
// and removed; ordering, any-hit and truncation; the same bytes on 8 threads.

#include <algorithm>
#include <string.h>
#include <thread>
#include <vector>

#include "query_scene.hpp"

using namespace test;

namespace {

constexpr uint32_t kBodies = 160;
constexpr uint32_t kRounds = 20;
constexpr uint32_t kPerRound = 1500;   // 500 of each kind: 10k of each in all
constexpr uint32_t kCapacity = 6;
constexpr float kArea = 8.0f;          // host units (metres)

void random_body(Rng& rng, BodySpec& b)
{
    b.alive = true;
    b.disabled = rng.below(12) == 0;
    b.type = int32_t(rng.below(3));
    b.user = rng.below(100);
    b.pos = rng.vec(-kArea * 100, kArea * 100);
    b.rot = rng.rotation();
    b.shapes.clear();
    const uint32_t n = 1 + rng.below(3);
    for (uint32_t i = 0; i < n; ++i) {
        ShapeSpec s;
        s.geom = random_geom(rng, 20, 150);
        s.local_pos = rng.vec(-100, 100);
        s.local_rot = rng.rotation();
        s.block_mask = rng.next() & 7;
        s.overlap_mask = rng.next() & 7;
        s.channel = rng.below(4);
        s.mask_filter = rng.below(8) == 0 ? 1 : 0;
        if (rng.below(10) == 0) s.flags = 0;
        if (rng.below(8) == 0) s.flags |= AGES_PHYS_SHAPE_PROBE;
        if (rng.below(8) == 0) s.flags |= AGES_PHYS_SHAPE_COMPLEX;
        s.user = rng.next();
        b.shapes.push_back(s);
    }
}

ages_vec3 hv(const Vec3& v) { return ages_vec3{float(v.x), float(v.y), float(v.z)}; }

ages_phys_query random_query(Rng& rng, int32_t kind)
{
    ages_phys_query q = {};
    q.kind = kind;
    const Vec3 origin = rng.vec(-kArea, kArea);
    q.origin = hv(origin);
    // Aim near the middle so that most queries cross several bodies.
    const Vec3 target = rng.vec(-kArea * 0.5, kArea * 0.5);
    q.dir = hv((target - origin).get_safe_normal());
    if (!(q.dir.x != 0 || q.dir.y != 0 || q.dir.z != 0)) q.dir = ages_vec3{1, 0, 0};
    q.length = float(rng.range(0, 3 * kArea));
    if (rng.below(16) == 0) q.length = 0;
    const Rotation3 rot = rng.rotation();
    q.rotation = ages_quat{float(rot.x), float(rot.y), float(rot.z), float(rot.w)};
    const float scale = kind == AGES_PHYS_QUERY_OVERLAP ? 2.0f : 0.5f;
    switch (rng.below(3)) {
    case 0:
        q.geom = AGES_PHYS_GEOM_SPHERE;
        q.radius = float(rng.range(0.1, 1)) * scale;
        break;
    case 1:
        q.geom = AGES_PHYS_GEOM_BOX;
        q.p0 = ages_vec3{float(rng.range(0.1, 1)) * scale, float(rng.range(0.1, 1)) * scale,
                         float(rng.range(0.1, 1)) * scale};
        break;
    default:
        q.geom = AGES_PHYS_GEOM_CAPSULE;
        q.radius = float(rng.range(0.1, 0.6)) * scale;
        q.p0 = ages_vec3{0, -0.5f * scale, 0};
        q.p1 = ages_vec3{0, 0.5f * scale, 0};
        break;
    }
    q.filter_mode = rng.below(4) == 0 ? AGES_PHYS_QUERY_MODE_OBJECTS : AGES_PHYS_QUERY_MODE_CHANNEL;
    q.channel = rng.below(3);
    q.object_mask = rng.next() & 15;
    if (rng.below(2)) q.flags |= AGES_PHYS_QUERY_MULTI;
    if (rng.below(8) == 0) q.flags |= AGES_PHYS_QUERY_ANY;
    if (rng.below(3) == 0) q.flags |= AGES_PHYS_QUERY_PROBES;
    if (rng.below(4) == 0) q.flags |= AGES_PHYS_QUERY_COMPLEX;
    if (rng.below(2)) q.flags |= AGES_PHYS_QUERY_MTD;
    if (rng.below(2)) q.flags |= AGES_PHYS_QUERY_FACE_INDEX;
    q.ignore_mask_filter = rng.below(4) == 0 ? 1 : 0;
    q.ignore_body.id = rng.below(4) == 0 ? 1 + rng.below(kBodies) : 0;
    q.max_hits = rng.below(4) == 0 ? 1 + rng.below(3) : 0;
    return q;
}

// --- reference ---------------------------------------------------------------------

struct Ref {
    ages_phys_hit hit;
    bool block;
};

bool ref_less(const Ref& a, const Ref& b, bool by_distance)
{
    if (by_distance && a.hit.distance != b.hit.distance) return a.hit.distance < b.hit.distance;
    if (a.hit.body.id != b.hit.body.id) return a.hit.body.id < b.hit.body.id;
    return a.hit.shape < b.hit.shape;
}

// Every shape the query accepts and reaches, tested one by one.
std::vector<Ref> brute(const Scene& scene, const ages_phys_query& q)
{
    const Units& u = scene.scene.units;
    QueryProbe p = {};
    p.kind = q.kind;
    p.tm.translation = u.vec_in(q.origin);
    p.mtd = (q.flags & AGES_PHYS_QUERY_MTD) != 0;
    if (q.kind != AGES_PHYS_QUERY_OVERLAP) {
        p.dir = Units::dir_in(q.dir).get_safe_normal();
        p.length = u.length_in(q.length);
    }
    if (q.kind != AGES_PHYS_QUERY_RAY) {
        p.tm.rotation = Units::rot_in(q.rotation);
        if (q.geom == AGES_PHYS_GEOM_SPHERE) query_geom_sphere(u.length_in(q.radius), p.geom);
        if (q.geom == AGES_PHYS_GEOM_BOX) query_geom_box(u.vec_in(q.p0), 0, p.geom);
        if (q.geom == AGES_PHYS_GEOM_CAPSULE) {
            query_geom_capsule(u.vec_in(q.p0), u.vec_in(q.p1), u.length_in(q.radius), p.geom);
        }
    }

    std::vector<Ref> out;
    for (uint32_t slot = 0; slot < scene.bodies.size(); ++slot) {
        const BodySpec& b = scene.bodies[slot];
        if (!b.alive || b.disabled || (q.ignore_body.id && q.ignore_body.id == slot + 1)) continue;
        bool has_complex = false;
        for (const ShapeSpec& s : b.shapes) has_complex |= (s.flags & AGES_PHYS_SHAPE_COMPLEX) != 0;
        for (uint32_t i = 0; i < b.shapes.size(); ++i) {
            const ShapeSpec& s = b.shapes[i];
            const bool complex_query = (q.flags & AGES_PHYS_QUERY_COMPLEX) != 0;
            if (!(s.flags & AGES_PHYS_SHAPE_QUERY)) continue;
            if ((s.flags & AGES_PHYS_SHAPE_PROBE) && !(q.flags & AGES_PHYS_QUERY_PROBES)) continue;
            if (s.flags & AGES_PHYS_SHAPE_COMPLEX) {
                if (!complex_query) continue;
            } else if (complex_query && has_complex) {
                continue;
            }
            if (s.mask_filter & q.ignore_mask_filter) continue;
            bool block, touch;
            if (q.filter_mode == AGES_PHYS_QUERY_MODE_OBJECTS) {
                block = (q.object_mask >> s.channel) & 1;
                touch = false;
            } else {
                block = (s.block_mask >> q.channel) & 1;
                touch = !block && ((s.overlap_mask >> q.channel) & 1);
            }
            if (!block && !touch) continue;

            QueryShape shape;
            Scene::shape(&scene, slot, i, shape);
            CandidateHit c;
            if (!query_narrow(p, shape, p.length, c)) continue;
            Ref r = {};
            r.block = block;
            r.hit.body.id = slot + 1;
            r.hit.shape = i;
            r.hit.face = (q.flags & AGES_PHYS_QUERY_FACE_INDEX) && c.face_index >= 0 ? uint32_t(c.face_index)
                                                                                     : AGES_PHYS_INDEX_NONE;
            r.hit.position = u.vec_out(c.position);
            r.hit.distance = u.length_out(c.distance);
            r.hit.normal = Units::dir_out(c.normal);
            r.hit.flags = (block ? AGES_PHYS_HIT_BLOCKING : 0u) | (c.initial ? AGES_PHYS_HIT_INITIAL_OVERLAP : 0u) |
                          ((s.flags & AGES_PHYS_SHAPE_PROBE) ? AGES_PHYS_HIT_PROBE : 0u);
            r.hit.shape_user = s.user;
            out.push_back(r);
        }
    }
    return out;
}

struct Stats {
    uint32_t hits = 0, truncated = 0, initial = 0, touches = 0, empty = 0;
};

void compare(const Scene& scene, const ages_phys_query& q, const ages_phys_hit* got, uint32_t word, uint32_t id,
             Stats& stats)
{
    const bool overlap = q.kind == AGES_PHYS_QUERY_OVERLAP;
    const uint32_t count = word & ~AGES_PHYS_COUNT_TRUNCATED;
    const bool truncated = (word & AGES_PHYS_COUNT_TRUNCATED) != 0;
    const uint32_t capacity = q.max_hits && q.max_hits < kCapacity ? q.max_hits : kCapacity;
    std::vector<Ref> all = brute(scene, q);
    std::sort(all.begin(), all.end(), [&](const Ref& a, const Ref& b) { return ref_less(a, b, !overlap); });

    stats.hits += count;
    stats.truncated += truncated;
    stats.empty += count == 0;
    for (uint32_t i = 0; i < count; ++i) {
        stats.initial += (got[i].flags & AGES_PHYS_HIT_INITIAL_OVERLAP) != 0;
        stats.touches += (got[i].flags & AGES_PHYS_HIT_BLOCKING) == 0;
    }

    if (q.flags & AGES_PHYS_QUERY_ANY) {
        bool any_block = false;
        for (const Ref& r : all) any_block |= r.block;
        EXPECT(count == (any_block ? 1u : 0u), "query %u any: count %u block %d", id, count, int(any_block));
        if (count) {
            bool found = false;
            for (const Ref& r : all) found |= r.block && memcmp(&r.hit, &got[0], sizeof(r.hit)) == 0;
            EXPECT(found, "query %u any: hit is not a blocking hit", id);
        }
        return;
    }

    std::vector<ages_phys_hit> want;
    bool want_truncated = false;
    if (overlap) {
        for (const Ref& r : all) want.push_back(r.hit);
        want_truncated = want.size() > capacity;
        if (want_truncated) want.resize(capacity);
    } else {
        const Ref* block = nullptr;
        for (const Ref& r : all) {
            if (r.block) {
                block = &r;
                break;
            }
        }
        if (q.flags & AGES_PHYS_QUERY_MULTI) {
            for (const Ref& r : all) {
                if (!r.block && (!block || r.hit.distance <= block->hit.distance)) want.push_back(r.hit);
            }
        }
        want_truncated = want.size() > capacity;
        if (want_truncated) want.resize(capacity);
        if (block) {
            if (want.size() < capacity) want.push_back(block->hit);
            else want_truncated = true;
        }
    }
    EXPECT(count == want.size(), "query %u kind %d flags %u: count %u want %zu", id, q.kind, q.flags, count,
           want.size());
    EXPECT(truncated == want_truncated, "query %u: truncated %d want %d", id, int(truncated), int(want_truncated));
    for (uint32_t i = 0; i < count && i < want.size(); ++i) {
        EXPECT(memcmp(&want[i], &got[i], sizeof(want[i])) == 0,
               "query %u kind %d flags %u hit %u: body %llu/%u d %g want %llu/%u d %g", id, q.kind, q.flags, i,
               static_cast<unsigned long long>(got[i].body.id), got[i].shape, double(got[i].distance),
               static_cast<unsigned long long>(want[i].body.id), want[i].shape, double(want[i].distance));
    }
}

}  // namespace

int main()
{
    Rng rng;
    Scene scene(kBodies);
    std::vector<ages_phys_query> queries(kPerRound);
    std::vector<ages_phys_hit> hits(kPerRound * kCapacity), threaded_hits(kPerRound * kCapacity);
    std::vector<uint32_t> counts(kPerRound), threaded_counts(kPerRound);
    Stats stats[3];

    for (uint32_t i = 0; i < kBodies; ++i) {
        random_body(rng, scene.bodies[i]);
        scene.sync(i);
    }
    for (uint32_t round = 0; round < kRounds; ++round) {
        // Churn: remove, (re)insert and move bodies.
        for (uint32_t k = 0; k < kBodies / 4; ++k) {
            const uint32_t i = rng.below(kBodies);
            BodySpec& b = scene.bodies[i];
            switch (rng.below(4)) {
            case 0:
                b.alive = false;
                break;
            case 1:
                random_body(rng, b);
                break;
            default:
                b.pos = b.pos + rng.vec(-200, 200);
                b.rot = rng.rotation();
                break;
            }
            scene.sync(i);
        }
        scene.partition.tick();

        for (uint32_t i = 0; i < kPerRound; ++i) queries[i] = random_query(rng, 1 + int32_t(i % 3));
        memset(hits.data(), 0, hits.size() * sizeof(ages_phys_hit));
        memset(threaded_hits.data(), 0, threaded_hits.size() * sizeof(ages_phys_hit));

        ages_phys_query_batch batch = {};
        batch.queries = ages_cview{queries.data(), kPerRound, sizeof(ages_phys_query), 0};
        batch.hits = ages_view{hits.data(), hits.size(), sizeof(ages_phys_hit), 0};
        batch.counts = ages_view{counts.data(), counts.size(), sizeof(uint32_t), 0};
        batch.per_query_capacity = kCapacity;
        EXPECT(query_run(scene.scene, &batch, 0, kPerRound) == AGES_OK, "round %u", round);

        batch.hits.data = threaded_hits.data();
        batch.counts.data = threaded_counts.data();
        std::vector<std::thread> threads;
        for (uint32_t t = 0; t < 8; ++t) {
            threads.emplace_back([&, t] {
                query_run(scene.scene, &batch, kPerRound * t / 8, kPerRound * (t + 1) / 8);
            });
        }
        for (std::thread& t : threads) t.join();
        EXPECT(counts == threaded_counts, "round %u: threaded counts differ", round);
        EXPECT(memcmp(hits.data(), threaded_hits.data(), hits.size() * sizeof(ages_phys_hit)) == 0,
               "round %u: threaded hits differ", round);

        for (uint32_t i = 0; i < kPerRound; ++i) {
            compare(scene, queries[i], &hits[size_t(i) * kCapacity], counts[i], round * kPerRound + i, stats[i % 3]);
        }
        if (g_failures > 20) break;
    }

    // A bad query leaves count 0 and fails the call; the others still run.
    ages_phys_query bad[2] = {random_query(rng, AGES_PHYS_QUERY_RAY), random_query(rng, AGES_PHYS_QUERY_RAY)};
    bad[0].dir = ages_vec3{0, 0, 0};
    ages_phys_query_batch batch = {};
    batch.queries = ages_cview{bad, 2, sizeof(ages_phys_query), 0};
    batch.hits = ages_view{hits.data(), hits.size(), sizeof(ages_phys_hit), 0};
    batch.counts = ages_view{counts.data(), counts.size(), sizeof(uint32_t), 0};
    batch.per_query_capacity = kCapacity;
    counts[0] = 77;
    EXPECT(query_run(scene.scene, &batch, 0, 2) == AGES_ERR_INVALID_ARG, "zero direction accepted");
    EXPECT(counts[0] == 0, "bad query count %u", counts[0]);
    batch.per_query_capacity = 0;
    EXPECT(query_run(scene.scene, &batch, 0, 2) == AGES_ERR_INVALID_ARG, "zero capacity accepted");

    for (int k = 0; k < 3; ++k) {
        printf("  kind %d: %u hits, %u empty, %u truncated, %u initial, %u touches\n", k + 1, stats[k].hits,
               stats[k].empty, stats[k].truncated, stats[k].initial, stats[k].touches);
        EXPECT(stats[k].hits > 1000 && stats[k].truncated > 10 && stats[k].touches > 100,
               "kind %d is not exercised", k + 1);
    }
    return finish("ages_phys_query_brute");
}
