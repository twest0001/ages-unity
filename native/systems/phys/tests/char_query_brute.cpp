// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Acceptance 2: the character query function. Random capsule and box sweeps,
// lines, overlaps and nav projections match a brute-force pass in three host
// spaces; initial overlaps against analytic depth and normal; sort order,
// self-ignore, surface, flags, truncation; the same bytes on 8 threads; a released
// or orphaned provider answers AGES_ERR_INVALID_HANDLE.

#include <algorithm>
#include <string.h>
#include <thread>
#include <vector>

#include "query_scene.hpp"
#include "src/world.hpp"

using namespace test;

namespace {

constexpr uint32_t kBodies = 90;
constexpr uint32_t kQueries = 4000;

// A host space as the images of right, up and forward.
struct Basis {
    const char* name;
    Vec3 r, u, f;
    float meters_per_unit;
    int32_t handedness;

    ages_space space() const
    {
        ages_space s = {};
        s.size = sizeof(s);
        s.version = AGES_SPACE_VERSION;
        s.right = ages_vec3{float(r.x), float(r.y), float(r.z)};
        s.up = ages_vec3{float(u.x), float(u.y), float(u.z)};
        s.forward = ages_vec3{float(f.x), float(f.y), float(f.z)};
        s.handedness = handedness;
        s.meters_per_unit = meters_per_unit;
        return s;
    }
    Real det() const { return Vec3::dot(r, Vec3::cross(u, f)); }
    // Logical (right, up, forward) to host axes, same unit.
    Vec3 map(const Vec3& v) const { return r * v.x + u * v.y + f * v.z; }
    Vec3 unmap(const Vec3& v) const { return Vec3(Vec3::dot(v, r), Vec3::dot(v, u), Vec3::dot(v, f)); }
    Rotation3 map(const Rotation3& q) const
    {
        const Vec3 v = map(Vec3(q.x, q.y, q.z)) * det();
        return Rotation3(v.x, v.y, v.z, q.w);
    }
    // Logical metres to host units.
    ages_vec3 point(const Vec3& metres) const
    {
        const Vec3 h = map(metres) / Real(meters_per_unit);
        return ages_vec3{float(h.x), float(h.y), float(h.z)};
    }
    float len(Real metres) const { return float(metres / meters_per_unit); }
};

const Basis kBases[3] = {
    {"y-up left", Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), 1.0f, AGES_HANDED_LEFT},
    {"z-up left cm", Vec3(0, 1, 0), Vec3(0, 0, 1), Vec3(1, 0, 0), 0.01f, AGES_HANDED_LEFT},
    {"z-up right", Vec3(1, 0, 0), Vec3(0, 0, 1), Vec3(0, 1, 0), 1.0f, AGES_HANDED_RIGHT},
};

// The same logical world (sizes in cm) in one host space.
void fill_scene(Scene& scene, const Basis& basis)
{
    Rng rng;
    for (uint32_t i = 0; i < kBodies; ++i) {
        BodySpec& b = scene.bodies[i];
        b = BodySpec();
        b.alive = true;
        b.disabled = rng.below(15) == 0;
        b.type = int32_t(rng.below(3));
        b.user = rng.below(6);
        b.pos = basis.map(rng.vec(-600, 600));
        b.rot = basis.map(rng.rotation());
        const uint32_t n = 1 + rng.below(3);
        for (uint32_t k = 0; k < n; ++k) {
            ShapeSpec s;
            GeomRef g = random_geom(rng, 25, 160);
            g.p0 = basis.map(g.p0);
            g.p1 = basis.map(g.p1);
            if (g.type == GeomType::Box) {
                // The basis is a permutation: keep p0 the minimum corner.
                const Vec3 half = g.p1;
                g.p1 = Vec3(fabs(half.x), fabs(half.y), fabs(half.z));
                g.p0 = -g.p1;
            }
            s.geom = g;
            s.local_pos = basis.map(rng.vec(-90, 90));
            s.local_rot = basis.map(rng.rotation());
            s.block_mask = rng.below(5) ? 1 : 2;
            if (rng.below(10) == 0) s.flags |= AGES_PHYS_SHAPE_PROBE;
            if (rng.below(8) == 0) s.flags |= AGES_PHYS_SHAPE_COMPLEX;
            if (rng.below(8) == 0) s.flags |= AGES_PHYS_SHAPE_NO_STEP_UP;
            if (rng.below(8) == 0) s.flags |= AGES_PHYS_SHAPE_SLOPE_OVERRIDE;
            if (rng.below(12) == 0) s.flags &= ~AGES_PHYS_SHAPE_QUERY;
            s.walkable_slope_cos = 0.5f + float(k) * 0.1f;
            s.surface = i * 8 + k + 1;   // names the shape in a hit
            b.shapes.push_back(s);
        }
        scene.sync(i);
    }
}

// A query in logical metres.
struct LogicalQuery {
    int32_t kind;
    Vec3 start, end;
    Rotation3 rotation;
    Real radius, half_height;
    Vec3 box_half;
    uint64_t user;
    uint32_t channel;
};

LogicalQuery random_logical(Rng& rng)
{
    LogicalQuery q = {};
    q.kind = 1 + int32_t(rng.below(5));
    q.start = rng.vec(-6, 6);
    q.end = q.start + rng.direction() * rng.range(0, 6);
    if (rng.below(16) == 0) q.end = q.start;
    q.rotation = rng.below(2) ? Rotation3::from_axis_angle(Vec3(0, 1, 0), rng.range(-3, 3)) : rng.rotation();
    q.radius = rng.range(0.15, 0.6);
    q.half_height = q.radius + (rng.below(8) ? rng.range(0, 0.9) : 0);
    q.box_half = Vec3(rng.range(0.1, 0.7), rng.range(0.1, 0.9), rng.range(0.1, 0.5));
    q.user = rng.below(6);
    q.channel = rng.below(2);
    return q;
}

ages_phys_char_query to_host(const Basis& b, const LogicalQuery& q)
{
    ages_phys_char_query h = {};
    h.kind = q.kind;
    h.user = q.user;
    h.channel = q.channel;
    h.start = b.point(q.start);
    h.end = b.point(q.end);
    const Rotation3 r = b.map(q.rotation);
    h.rotation = ages_quat{float(r.x), float(r.y), float(r.z), float(r.w)};
    h.radius = b.len(q.radius);
    h.half_height = b.len(q.half_height);
    h.box_half = ages_vec3{b.len(q.box_half.x), b.len(q.box_half.y), b.len(q.box_half.z)};
    if (q.kind == AGES_PHYS_CHAR_QUERY_NAV_PROJECT) {
        h.box_half = ages_vec3{b.len(q.box_half.x), b.len(q.box_half.y * 4), b.len(q.box_half.z)};
    }
    return h;
}

// --- reference ---------------------------------------------------------------------

struct Ref {
    CandidateHit hit;
    uint32_t slot, shape;
};

bool ref_blocks(const BodySpec& b, const ShapeSpec& s, uint32_t flags, const ages_phys_char_query& q)
{
    if (!(s.flags & AGES_PHYS_SHAPE_QUERY) || (s.flags & AGES_PHYS_SHAPE_PROBE)) return false;
    bool has_complex = false;
    for (const ShapeSpec& o : b.shapes) has_complex |= (o.flags & AGES_PHYS_SHAPE_COMPLEX) != 0;
    const bool complex_query = (flags & AGES_PHYS_CQ_COMPLEX) != 0;
    if (s.flags & AGES_PHYS_SHAPE_COMPLEX) {
        if (!complex_query) return false;
    } else if (complex_query && has_complex) {
        return false;
    }
    if ((flags & AGES_PHYS_CQ_IGNORE_SELF) && q.user != 0 && b.user == q.user) return false;
    return (s.block_mask >> q.channel) & 1;
}

std::vector<Ref> brute(const Scene& scene, uint32_t flags, const ages_phys_char_query& q, const QueryProbe& probe)
{
    std::vector<Ref> out;
    for (uint32_t slot = 0; slot < scene.bodies.size(); ++slot) {
        const BodySpec& b = scene.bodies[slot];
        if (!b.alive || b.disabled) continue;
        for (uint32_t i = 0; i < b.shapes.size(); ++i) {
            if (!ref_blocks(b, b.shapes[i], flags, q)) continue;
            QueryShape shape;
            Scene::shape(&scene, slot, i, shape);
            Ref r = {};
            r.slot = slot;
            r.shape = i;
            if (query_narrow(probe, shape, probe.length, r.hit)) out.push_back(r);
        }
    }
    return out;
}

bool same3(const ages_vec3& a, const ages_vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

void check_hit(const Scene& scene, uint32_t flags, const Ref& r, Real length, const ages_phys_char_hit& got,
               uint32_t id)
{
    const Units& u = scene.scene.units;
    const BodySpec& b = scene.bodies[r.slot];
    const ShapeSpec& s = b.shapes[r.shape];
    EXPECT(got.surface == s.surface, "query %u: surface %u want %u", id, got.surface, s.surface);
    uint32_t want = AGES_PHYS_CHAR_HIT_BLOCKING;
    if (r.hit.initial) want |= AGES_PHYS_CHAR_HIT_START_PENETRATING;
    if (s.flags & AGES_PHYS_SHAPE_NO_STEP_UP) want |= AGES_PHYS_CHAR_HIT_NO_STEP_UP;
    if (s.flags & AGES_PHYS_SHAPE_SLOPE_OVERRIDE) want |= AGES_PHYS_CHAR_HIT_SLOPE_OVERRIDE;
    const bool moving = b.type != AGES_PHYS_BODY_STATIC;
    if (moving && b.user && (flags & AGES_PHYS_CQ_MOVING_BASES)) want |= AGES_PHYS_CHAR_HIT_DYNAMIC_BODY;
    EXPECT(got.flags == want, "query %u: flags %u want %u", id, got.flags, want);
    EXPECT(got.body == (moving ? b.user : 0), "query %u: body %llu", id, static_cast<unsigned long long>(got.body));
    const float time = r.hit.initial || !(length > 0) ? 0.0f : float(r.hit.distance / length);
    EXPECT(fabsf(got.time - time) < 1e-5f, "query %u: time %g want %g", id, double(got.time), double(time));
    EXPECT(got.normal.x == float(r.hit.normal.x) && got.normal.y == float(r.hit.normal.y) &&
               got.normal.z == float(r.hit.normal.z),
           "query %u: normal", id);
    EXPECT(same3(got.impact_point, u.vec_out(r.hit.position)), "query %u: impact point", id);
    const float depth = r.hit.initial ? u.length_out(r.hit.depth) : 0.0f;
    EXPECT(got.penetration_depth == depth, "query %u: depth %g want %g", id, double(got.penetration_depth),
           double(depth));
}

struct Stats {
    uint32_t kind[6] = {}, initial = 0, blocks = 0, truncated = 0, nav = 0, overlap_blocked = 0;
};

void compare(const Scene& scene, const Basis& basis, uint32_t flags, const ages_phys_char_query& q,
             const ages_phys_char_query_result& got, uint32_t id, Stats& stats)
{
    const Units& u = scene.scene.units;
    const Vec3 up = basis.u;
    const Vec3 start = u.vec_in(q.start);
    const Vec3 delta = u.vec_in(q.end) - start;
    const Real length = delta.size();

    QueryProbe probe = {};
    probe.tm.translation = start;
    probe.length = length;
    if (length > Real(1e-4)) probe.dir = delta / length;

    ++stats.kind[q.kind];
    if (q.kind == AGES_PHYS_CHAR_QUERY_NAV_PROJECT || q.kind == AGES_PHYS_CHAR_QUERY_LINE) {
        probe.kind = AGES_PHYS_QUERY_RAY;
        bool enabled = true;
        if (q.kind == AGES_PHYS_CHAR_QUERY_NAV_PROJECT) {
            enabled = (flags & AGES_PHYS_CQ_NAV_FROM_GEOMETRY) != 0;
            const Real extent = u.length_in(q.box_half.y);
            probe.tm.translation = start + up * extent;
            probe.dir = -up;
            probe.length = extent * 2;
        } else if (!(length > Real(1e-4))) {
            enabled = false;
        }
        std::vector<Ref> all;
        if (enabled) all = brute(scene, flags, q, probe);
        const Ref* best = nullptr;
        for (const Ref& r : all) {
            if (!best || r.hit.distance < best->hit.distance) best = &r;
        }
        EXPECT(got.hit_count == (best ? 1u : 0u), "query %u ray: count %u", id, got.hit_count);
        const uint32_t want_flags = best && q.kind == AGES_PHYS_CHAR_QUERY_NAV_PROJECT
                                        ? AGES_PHYS_CHAR_RESULT_NAV_FOUND
                                        : 0u;
        EXPECT(got.flags == want_flags, "query %u ray: result flags %u", id, got.flags);
        if (best && got.hit_count == 1) {
            check_hit(scene, flags, *best, probe.length, got.hits[0], id);
            if (q.kind == AGES_PHYS_CHAR_QUERY_NAV_PROJECT) {
                EXPECT(same3(got.hits[0].location, u.vec_out(best->hit.position)), "query %u: nav location", id);
                ++stats.nav;
            }
        }
        return;
    }

    probe.mtd = true;
    probe.tm.rotation = Units::rot_in(q.rotation);
    const bool overlap = q.kind == AGES_PHYS_CHAR_QUERY_OVERLAP;
    probe.kind = !overlap && length > Real(1e-4) ? AGES_PHYS_QUERY_SWEEP : AGES_PHYS_QUERY_OVERLAP;
    if (q.kind == AGES_PHYS_CHAR_QUERY_SWEEP_BOX) {
        const Vec3 half = basis.map(Vec3(u.length_in(q.box_half.x), u.length_in(q.box_half.y),
                                         u.length_in(q.box_half.z)));
        query_geom_box(Vec3(fabs(half.x), fabs(half.y), fabs(half.z)), 0, probe.geom);
    } else {
        const Real radius = u.length_in(q.radius);
        const Real segment = u.length_in(q.half_height) - radius;
        if (segment > Real(1e-4)) query_geom_capsule(up * -segment, up * segment, radius, probe.geom);
        else query_geom_sphere(radius, probe.geom);
    }
    std::vector<Ref> all = brute(scene, flags, q, probe);

    if (overlap) {
        EXPECT(got.hit_count == 0, "query %u overlap: hits", id);
        EXPECT(got.flags == (all.empty() ? 0u : AGES_PHYS_CHAR_RESULT_OVERLAP_BLOCKED), "query %u overlap: %u", id,
               got.flags);
        stats.overlap_blocked += !all.empty();
        return;
    }

    std::vector<Ref> initial;
    const Ref* first = nullptr;
    for (const Ref& r : all) {
        if (r.hit.initial) initial.push_back(r);
        else if (!first || r.hit.distance < first->hit.distance) first = &r;
    }
    std::stable_sort(initial.begin(), initial.end(),
                     [](const Ref& a, const Ref& b) { return a.hit.depth > b.hit.depth; });
    const size_t total = initial.size() + (first ? 1 : 0);
    std::vector<Ref> want = initial;
    if (first) want.push_back(*first);
    if (want.size() > 4) want.resize(4);

    EXPECT(got.hit_count == want.size(), "query %u kind %d: count %u want %zu", id, q.kind, got.hit_count,
           want.size());
    EXPECT(got.flags == (total > 4 ? AGES_PHYS_CHAR_RESULT_TRUNCATED : 0u), "query %u: result flags %u", id,
           got.flags);
    for (uint32_t i = 0; i < got.hit_count && i < want.size(); ++i) {
        check_hit(scene, flags, want[i], length, got.hits[i], id);
        if (want[i].hit.initial) ++stats.initial;
        else ++stats.blocks;
    }
    stats.truncated += total > 4;
}

// The same logical query must give the same logical answer in every space.
void compare_spaces(const Basis& a, const ages_phys_char_query_result& ra, const Basis& b,
                    const ages_phys_char_query_result& rb, uint32_t id, uint32_t& mismatches)
{
    bool same = ra.hit_count == rb.hit_count && ra.flags == rb.flags;
    for (uint32_t i = 0; same && i < ra.hit_count; ++i) {
        const ages_phys_char_hit& x = ra.hits[i];
        const ages_phys_char_hit& y = rb.hits[i];
        same = x.surface == y.surface && x.flags == y.flags && fabsf(x.time - y.time) < 1e-3f &&
               fabs(Real(x.penetration_depth) * a.meters_per_unit - Real(y.penetration_depth) * b.meters_per_unit) <
                   2e-3;
    }
    if (!same && ++mismatches <= 3) {
        printf("  note: query %u differs between %s and %s (%u/%u hits)\n", id, a.name, b.name, ra.hit_count,
               rb.hit_count);
    }
}

void random_matches_brute()
{
    std::vector<ages_phys_char_query_result> first_space(kQueries);
    std::vector<LogicalQuery> logical(kQueries);
    Rng rng;
    for (LogicalQuery& q : logical) q = random_logical(rng);
    uint32_t mismatches = 0;

    for (int space_index = 0; space_index < 3; ++space_index) {
        const Basis& basis = kBases[space_index];
        const ages_space space = basis.space();
        Scene scene(kBodies, &space);
        fill_scene(scene, basis);
        std::vector<ages_phys_char_query> queries(kQueries);
        for (uint32_t i = 0; i < kQueries; ++i) queries[i] = to_host(basis, logical[i]);

        Stats stats;
        const uint32_t flag_sets[3] = {
            AGES_PHYS_CQ_IGNORE_SELF | AGES_PHYS_CQ_MOVING_BASES | AGES_PHYS_CQ_NAV_FROM_GEOMETRY,
            0,
            AGES_PHYS_CQ_COMPLEX | AGES_PHYS_CQ_NAV_FROM_GEOMETRY,
        };
        for (uint32_t pass = 0; pass < 3; ++pass) {
            const uint32_t flags = flag_sets[pass];
            std::vector<ages_phys_char_query_result> results(kQueries), threaded(kQueries);
            EXPECT(char_query_run(scene.scene, flags, queries.data(), kQueries, results.data()) == AGES_OK, "run");
            std::vector<std::thread> threads;
            for (uint32_t t = 0; t < 8; ++t) {
                threads.emplace_back([&, t] {
                    const uint32_t begin = kQueries * t / 8, end = kQueries * (t + 1) / 8;
                    char_query_run(scene.scene, flags, queries.data() + begin, end - begin, threaded.data() + begin);
                });
            }
            for (std::thread& t : threads) t.join();
            EXPECT(memcmp(results.data(), threaded.data(), kQueries * sizeof(results[0])) == 0,
                   "%s: threaded results differ", basis.name);
            for (uint32_t i = 0; i < kQueries; ++i) compare(scene, basis, flags, queries[i], results[i], i, stats);
            if (pass == 0) {
                if (space_index == 0) first_space = results;
                else {
                    for (uint32_t i = 0; i < kQueries; ++i) {
                        compare_spaces(kBases[0], first_space[i], basis, results[i], i, mismatches);
                    }
                }
            }
            if (g_failures > 20) return;
        }
        printf("  %s: %u initial, %u blocks, %u truncated, %u nav, %u overlap blocked\n", basis.name,
               stats.initial, stats.blocks, stats.truncated, stats.nav, stats.overlap_blocked);
        EXPECT(stats.initial > 500 && stats.blocks > 500 && stats.truncated > 0 && stats.nav > 50 &&
                   stats.overlap_blocked > 50,
               "%s is not exercised", basis.name);
    }
    printf("  space differences: %u of %u\n", mismatches, 2 * kQueries);
    EXPECT(mismatches <= 2 * kQueries / 1000, "%u queries differ between spaces", mismatches);
}

// --- analytic cases, in metres, Y up -------------------------------------------------

BodySpec solid(const Vec3& pos_cm, const GeomRef& g, uint32_t surface)
{
    BodySpec b;
    b.alive = true;
    b.pos = pos_cm;
    ShapeSpec s;
    s.geom = g;
    s.surface = surface;
    b.shapes.push_back(s);
    return b;
}

ages_phys_char_query capsule_query(const Vec3& start, const Vec3& end)
{
    ages_phys_char_query q = {};
    q.kind = AGES_PHYS_CHAR_QUERY_SWEEP_CAPSULE;
    q.start = ages_vec3{float(start.x), float(start.y), float(start.z)};
    q.end = ages_vec3{float(end.x), float(end.y), float(end.z)};
    q.rotation = ages_quat{0, 0, 0, 1};
    q.radius = 0.3f;
    q.half_height = 0.9f;
    return q;
}

ages_phys_char_query_result ask(const Scene& scene, uint32_t flags, const ages_phys_char_query& q)
{
    ages_phys_char_query_result r;
    EXPECT(char_query_run(scene.scene, flags, &q, 1, &r) == AGES_OK, "query rejected");
    return r;
}

void analytic()
{
    Scene scene(8);
    GeomRef floor = {}, ball = {};
    query_geom_box(Vec3(500, 50, 500), 0, floor);
    query_geom_sphere(50, ball);
    scene.put(0, solid(Vec3(0, -50, 0), floor, 7));   // top at y = 0

    // Capsule bottom 0.2 m below the floor's top, then moving down.
    ages_phys_char_query_result r = ask(scene, 0, capsule_query(Vec3(0, 0.7, 0), Vec3(0, -1, 0)));
    EXPECT(r.hit_count == 1, "floor overlap: %u hits", r.hit_count);
    EXPECT(r.hits[0].flags == (AGES_PHYS_CHAR_HIT_BLOCKING | AGES_PHYS_CHAR_HIT_START_PENETRATING), "flags %u",
           r.hits[0].flags);
    EXPECT(fabsf(r.hits[0].penetration_depth - 0.2f) < 1e-3f, "depth %g", double(r.hits[0].penetration_depth));
    EXPECT(r.hits[0].normal.y > 0.999f, "normal %g %g %g", double(r.hits[0].normal.x), double(r.hits[0].normal.y),
           double(r.hits[0].normal.z));
    EXPECT(r.hits[0].time == 0 && r.hits[0].distance == 0 && r.hits[0].surface == 7 && r.hits[0].body == 0,
           "initial hit fields");

    // Sweeping down onto the floor from 1 m: contact when the centre is at 0.9.
    r = ask(scene, 0, capsule_query(Vec3(0, 1.9, 0), Vec3(0, -0.1, 0)));
    EXPECT(r.hit_count == 1 && fabsf(r.hits[0].time - 0.5f) < 1e-3f, "sweep time %g", double(r.hits[0].time));
    EXPECT(fabsf(r.hits[0].distance - 1.0f) < 2e-3f && fabsf(r.hits[0].location.y - 0.9f) < 2e-3f, "sweep location");
    EXPECT(r.hits[0].impact_normal.y > 0.999f && fabsf(r.hits[0].impact_point.y) < 2e-3f, "sweep impact");

    // A ball beside the capsule's segment: depth = radii - separation, normal away from the ball.
    scene.bodies[0].alive = false;
    scene.sync(0);
    scene.put(1, solid(Vec3(60, 100, 0), ball, 9));
    r = ask(scene, 0, capsule_query(Vec3(0, 1, 0), Vec3(0, 1, 0)));
    EXPECT(r.hit_count == 1 && fabsf(r.hits[0].penetration_depth - 0.2f) < 1e-3f, "ball depth %g",
           double(r.hits[0].penetration_depth));
    EXPECT(r.hits[0].normal.x < -0.999f, "ball normal %g", double(r.hits[0].normal.x));

    // Six balls inside the capsule: four hits, deepest first, truncated.
    for (uint32_t i = 0; i < 6; ++i) {
        scene.put(1 + i, solid(Vec3(75 - 8.0 * i, 100, 0), ball, 20 + i));
    }
    r = ask(scene, 0, capsule_query(Vec3(0, 1, 0), Vec3(3, 1, 0)));
    EXPECT(r.hit_count == 4 && r.flags == AGES_PHYS_CHAR_RESULT_TRUNCATED, "truncation %u %u", r.hit_count, r.flags);
    for (uint32_t i = 0; i < r.hit_count; ++i) {
        EXPECT(r.hits[i].surface == 25 - i, "deepest first: hit %u is surface %u", i, r.hits[i].surface);
    }

    // Self-ignore: only with the flag and a non-zero user.
    for (uint32_t i = 0; i < 6; ++i) {
        scene.bodies[1 + i].alive = i < 2;
        scene.bodies[1 + i].user = i == 0 ? 42 : 0;
        scene.bodies[1 + i].type = AGES_PHYS_BODY_DYNAMIC;
        scene.sync(1 + i);
    }
    ages_phys_char_query q = capsule_query(Vec3(0, 1, 0), Vec3(0, 1, 0));
    q.user = 42;
    EXPECT(ask(scene, 0, q).hit_count == 2, "self not ignored without the flag");
    r = ask(scene, AGES_PHYS_CQ_IGNORE_SELF, q);
    EXPECT(r.hit_count == 1 && r.hits[0].surface == 21, "self ignored");
    q.user = 0;
    EXPECT(ask(scene, AGES_PHYS_CQ_IGNORE_SELF, q).hit_count == 2, "user 0 ignores nothing");
    r = ask(scene, AGES_PHYS_CQ_MOVING_BASES, q);
    for (uint32_t i = 0; i < r.hit_count; ++i) {
        const bool own = r.hits[i].surface == 20;
        EXPECT(r.hits[i].body == (own ? 42u : 0u), "body user");
        EXPECT(((r.hits[i].flags & AGES_PHYS_CHAR_HIT_DYNAMIC_BODY) != 0) == own, "dynamic flag");
    }

    // A line, and bad input.
    q = capsule_query(Vec3(-3, 1, 0), Vec3(3, 1, 0));
    q.kind = AGES_PHYS_CHAR_QUERY_LINE;
    r = ask(scene, 0, q);   // first ball: centre x = 0.67, radius 0.5
    EXPECT(r.hit_count == 1 && fabsf(r.hits[0].distance - 3.17f) < 2e-3f, "line distance %g",
           double(r.hits[0].distance));
    q.channel = 64;
    ages_phys_char_query_result bad;
    memset(&bad, 0x5a, sizeof(bad));
    EXPECT(char_query_run(scene.scene, 0, &q, 1, &bad) == AGES_ERR_INVALID_ARG && bad.hit_count == 0, "channel 64");
}

void provider_lifetime()
{
    Host host;
    Context ctx;
    ctx.host = ages::Host(&host.api);
    ctx.units = Units::from_space(host.space);
    World world, other;
    world.ctx = &ctx;
    other.ctx = &ctx;
    SpatialPartitionConfig pc;
    EXPECT(world.partition.init(&host.api, pc) && other.partition.init(&host.api, pc), "partition");

    CharQueryRegistry* registry = char_query_registry_new(&host.api);
    EXPECT(registry != nullptr, "registry");
    ages_phys_char_query_config config = {};
    config.size = sizeof(config);
    config.version = AGES_PHYS_CHAR_QUERY_CONFIG_VERSION;
    config.world.id = 5;
    ages_phys_char_provider a = {}, b = {}, c = {};
    EXPECT(char_query_provider(*registry, world, ages_phys_world{5}, &config, &a) == AGES_OK && a.query, "provider");

    const ages_phys_char_query q = capsule_query(Vec3(0, 1, 0), Vec3(0, 0, 0));
    ages_phys_char_query_result r;
    EXPECT(a.query(a.user, &q, 1, &r) == AGES_OK && r.hit_count == 0, "empty world");

    // Released: stale, also after the record is used again for another world.
    ages_phys_char_provider released = {};
    EXPECT(char_query_provider(*registry, world, ages_phys_world{5}, nullptr, &released) == AGES_OK &&
               !released.query,
           "release");
    memset(&r, 0x5a, sizeof(r));
    EXPECT(a.query(a.user, &q, 1, &r) == AGES_ERR_INVALID_HANDLE && r.hit_count == 0 && r.flags == 0, "stale");
    config.world.id = 6;
    EXPECT(char_query_provider(*registry, other, ages_phys_world{6}, &config, &b) == AGES_OK, "second world");
    EXPECT(a.query(a.user, &q, 1, &r) == AGES_ERR_INVALID_HANDLE, "stale after reuse");
    EXPECT(b.query(b.user, &q, 1, &r) == AGES_OK, "second provider");

    char_query_world_destroyed(*registry, other);
    EXPECT(b.query(b.user, &q, 1, &r) == AGES_ERR_INVALID_HANDLE, "stale after world destroy");

    config.version = 2;
    EXPECT(char_query_provider(*registry, world, ages_phys_world{6}, &config, &c) == AGES_ERR_VERSION, "version");
    char_query_registry_delete(registry);
    world.partition.shutdown();
    other.partition.shutdown();
}

}  // namespace

int main()
{
    random_matches_brute();
    analytic();
    provider_lifetime();
    return finish("ages_phys_char_query");
}
