// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Raycast, overlap and sweep of sphere, box and capsule against every shape,
// against reference geometry written here: segment and triangle distances for round
// shapes, swept separating axes for boxes. Meshes are tested triangle by triangle.
//
// AGES_PHYS_QUERY_CASES sets the cases per (operation, query, target) combination;
// the acceptance run uses 100000.

#include "core_common.hpp"
#include "epic/core/cook/cook.hpp"
#include "tests/test_support.hpp"

using namespace ages::phys;
using test::at;
using test::Rng;

namespace {

constexpr Real kTol = 1e-4;     // required accuracy, cm
constexpr Real kClear = 1e-3;   // a contact this deep must be found

Real dot(const Vec3& a, const Vec3& b) { return Vec3::dot(a, b); }
Vec3 cross(const Vec3& a, const Vec3& b) { return Vec3::cross(a, b); }
Real clamp01(Real t) { return t < 0 ? 0 : (t > 1 ? 1 : t); }

// ---- reference distances ----------------------------------------------------

Real segment_distance(const Vec3& p1, const Vec3& q1, const Vec3& p2, const Vec3& q2)
{
    const Vec3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    const Real a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
    Real s = 0, t = 0;
    if (a <= 1e-12) {
        t = e <= 1e-12 ? 0 : clamp01(f / e);
    } else {
        const Real c = dot(d1, r);
        if (e <= 1e-12) {
            s = clamp01(-c / a);
        } else {
            const Real b = dot(d1, d2), den = a * e - b * b;
            s = den > 1e-12 ? clamp01((b * f - c * e) / den) : 0;
            t = (b * s + f) / e;
            if (t < 0) {
                t = 0;
                s = clamp01(-c / a);
            } else if (t > 1) {
                t = 1;
                s = clamp01((b - c) / a);
            }
        }
    }
    return ((p1 + d1 * s) - (p2 + d2 * t)).size();
}

Real point_triangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c)
{
    const Vec3 n = cross(b - a, c - a);
    const Real n2 = dot(n, n);
    const Vec3 q = p - n * (dot(p - a, n) / n2);
    if (dot(cross(b - a, q - a), n) >= 0 && dot(cross(c - b, q - b), n) >= 0 && dot(cross(a - c, q - c), n) >= 0) {
        return (p - q).size();
    }
    const Real d0 = segment_distance(p, p, a, b), d1 = segment_distance(p, p, b, c), d2 = segment_distance(p, p, c, a);
    return d0 < d1 ? (d0 < d2 ? d0 : d2) : (d1 < d2 ? d1 : d2);
}

Real segment_triangle(const Vec3& p, const Vec3& q, const Vec3& a, const Vec3& b, const Vec3& c)
{
    const Vec3 n = cross(b - a, c - a);
    const Real dp = dot(p - a, n), dq = dot(q - a, n);
    if (dp * dq <= 0 && dp != dq) {
        const Vec3 x = p + (q - p) * (dp / (dp - dq));
        if (dot(cross(b - a, x - a), n) >= 0 && dot(cross(c - b, x - b), n) >= 0 && dot(cross(a - c, x - c), n) >= 0) {
            return 0;
        }
    }
    Real best = point_triangle(p, a, b, c);
    const Real other[4] = {point_triangle(q, a, b, c), segment_distance(p, q, a, b), segment_distance(p, q, b, c),
                           segment_distance(p, q, c, a)};
    for (Real d : other) best = d < best ? d : best;
    return best;
}

// A convex polytope in world space; a lone triangle is a flat one.
struct Poly {
    static constexpr int kVerts = 32, kTris = 64;
    Vec3 v[kVerts];
    int tri[kTris][3];
    Vec3 n[kTris];     // unit, outwards
    int nv = 0, nt = 0;
};

// Either a segment with a radius (a sphere has a == b) or a polytope.
struct Piece {
    bool round = false;
    Vec3 a, b;
    Real r = 0;
    Poly poly;
};

void finish_normals(Poly& p)
{
    Vec3 centre;
    for (int i = 0; i < p.nv; ++i) centre += p.v[i];
    centre = centre / Real(p.nv);
    for (int t = 0; t < p.nt; ++t) {
        const Vec3 a = p.v[p.tri[t][0]];
        Vec3 n = cross(p.v[p.tri[t][1]] - a, p.v[p.tri[t][2]] - a).get_safe_normal(0);
        if (p.nt > 1 && dot(n, centre - a) > 0) n = -n;
        p.n[t] = n;
    }
}

Real segment_poly(const Vec3& a, const Vec3& b, const Poly& p)
{
    if (p.nt > 1) {
        bool ia = true, ib = true;
        for (int t = 0; t < p.nt; ++t) {
            ia = ia && dot(p.n[t], a - p.v[p.tri[t][0]]) <= 0;
            ib = ib && dot(p.n[t], b - p.v[p.tri[t][0]]) <= 0;
        }
        if (ia || ib) return 0;
    }
    Real best = 1e300;
    for (int t = 0; t < p.nt; ++t) {
        const Real d = segment_triangle(a, b, p.v[p.tri[t][0]], p.v[p.tri[t][1]], p.v[p.tri[t][2]]);
        best = d < best ? d : best;
    }
    return best;
}

// When the query, translated along dir, is within e of the piece.
struct First {
    bool any = false;
    Real time = 0;
};
struct Reference {
    Real sep0 = 1e300;   // separation at time 0 (negative: overlapping)
    First loose;         // within +kTol: the library may report it
    First exact;         // touching
    bool clear = false;  // deeper than kClear: the library must report it
};

// Round pairs: the distance is convex in the translation, so search its minimum and
// bisect down to it.
template <class Distance>
Reference sweep_convex(Distance f, Real length)
{
    Reference r;
    r.sep0 = f(0.0);
    Real lo = 0, hi = length;
    for (int i = 0; i < 80 && hi - lo > 1e-9; ++i) {
        const Real a = lo + (hi - lo) / 3, b = hi - (hi - lo) / 3;
        if (f(a) < f(b)) hi = b;
        else lo = a;
    }
    const Real best_t = (lo + hi) / 2;
    Real best = f(best_t), at_t = best_t;
    if (r.sep0 < best) {
        best = r.sep0;
        at_t = 0;
    }
    if (f(length) < best) {
        best = f(length);
        at_t = length;
    }
    const auto first = [&](Real e, First& out) {
        if (best > e) return;
        out.any = true;
        if (r.sep0 <= e) return;
        Real t0 = 0, t1 = at_t;
        while (t1 - t0 > 1e-7) {
            const Real m = (t0 + t1) / 2;
            if (f(m) <= e) t1 = m;
            else t0 = m;
        }
        out.time = t1;
    };
    first(kTol, r.loose);
    first(0, r.exact);
    r.clear = best < -kClear;
    return r;
}

// Box against polytope: separating axes, each overlapping over an interval of time.
Reference sweep_sat(const Poly& q, const Poly& p, const Vec3* q_axes, const Vec3& dir, Real length)
{
    struct Interval {
        Real lo = 0, hi;
        bool ok = true;
        void add(Real qmin, Real qmax, Real pmin, Real pmax, Real v, Real e)
        {
            // qmin + v t <= pmax + e and qmax + v t >= pmin - e.
            const Real a = pmax + e - qmin, b = pmin - e - qmax;
            if (fabs(v) < 1e-12) {
                ok = ok && a >= 0 && b <= 0;
                return;
            }
            const Real t0 = v > 0 ? b / v : a / v, t1 = v > 0 ? a / v : b / v;
            lo = t0 > lo ? t0 : lo;
            hi = t1 < hi ? t1 : hi;
        }
    };
    Interval loose{0, length}, exact{0, length}, clear{0, length};
    Reference r;
    r.sep0 = -1e300;
    const auto axis = [&](Vec3 n) {
        const Real s = n.size();
        if (!(s > 1e-9)) return;
        n = n / s;
        Real qmin = 1e300, qmax = -1e300, pmin = 1e300, pmax = -1e300;
        for (int i = 0; i < q.nv; ++i) {
            const Real d = dot(n, q.v[i]);
            qmin = d < qmin ? d : qmin;
            qmax = d > qmax ? d : qmax;
        }
        for (int i = 0; i < p.nv; ++i) {
            const Real d = dot(n, p.v[i]);
            pmin = d < pmin ? d : pmin;
            pmax = d > pmax ? d : pmax;
        }
        const Real sep = (pmin - qmax) > (qmin - pmax) ? (pmin - qmax) : (qmin - pmax);
        r.sep0 = sep > r.sep0 ? sep : r.sep0;
        const Real v = dot(n, dir);
        loose.add(qmin, qmax, pmin, pmax, v, kTol);
        exact.add(qmin, qmax, pmin, pmax, v, 0);
        clear.add(qmin, qmax, pmin, pmax, v, -kClear);
    };
    for (int i = 0; i < 3; ++i) axis(q_axes[i]);
    for (int t = 0; t < p.nt; ++t) axis(p.n[t]);
    for (int t = 0; t < p.nt; ++t) {
        for (int e = 0; e < 3; ++e) {
            const Vec3 edge = p.v[p.tri[t][(e + 1) % 3]] - p.v[p.tri[t][e]];
            for (int i = 0; i < 3; ++i) axis(cross(q_axes[i], edge));
        }
    }
    const auto set = [](const Interval& in, First& out) {
        out.any = in.ok && in.lo <= in.hi;
        out.time = in.lo;
    };
    set(loose, r.loose);
    set(exact, r.exact);
    r.clear = clear.ok && clear.lo <= clear.hi;
    return r;
}

// ---- shapes -----------------------------------------------------------------

constexpr int kPieces = 8;
struct Scene {
    GeomRef ref;
    RigidTransform3 tm;
    Piece piece[kPieces];
    int count = 0;
    Vec3 centre;
    Real reach = 0;
};
struct Query {
    GeomRef ref;
    RigidTransform3 tm;
    Piece piece;
    Vec3 axes[3];    // box only
    Real size = 0;
};

Reference reference(const Query& q, const Piece& p, const Vec3& dir, Real length)
{
    if (q.piece.round && p.round) {
        return sweep_convex(
            [&](Real t) {
                const Vec3 d = dir * t;
                return segment_distance(q.piece.a + d, q.piece.b + d, p.a, p.b) - q.piece.r - p.r;
            },
            length);
    }
    if (q.piece.round) {
        return sweep_convex(
            [&](Real t) {
                const Vec3 d = dir * t;
                return segment_poly(q.piece.a + d, q.piece.b + d, p.poly) - q.piece.r;
            },
            length);
    }
    if (p.round) {
        return sweep_convex(
            [&](Real t) {
                const Vec3 d = dir * t;
                return segment_poly(p.a - d, p.b - d, q.piece.poly) - p.r;
            },
            length);
    }
    return sweep_sat(q.piece.poly, p.poly, q.axes, dir, length);
}

void box_poly(const Vec3& half, const RigidTransform3& tm, Poly& p)
{
    static const int tris[12][3] = {{0, 2, 1}, {1, 2, 3}, {4, 5, 6}, {5, 7, 6}, {0, 1, 4}, {1, 5, 4},
                                    {2, 6, 3}, {3, 6, 7}, {0, 4, 2}, {2, 4, 6}, {1, 3, 5}, {3, 7, 5}};
    p.nv = 8;
    for (int i = 0; i < 8; ++i) {
        const Vec3 c(i & 1 ? half.x : -half.x, i & 2 ? half.y : -half.y, i & 4 ? half.z : -half.z);
        p.v[i] = tm.transform_position_no_scale(c);
    }
    p.nt = 12;
    memcpy(p.tri, tris, sizeof tris);
    finish_normals(p);
}

TestHost g_host;
ages::Host host() { return ages::Host(&g_host.api); }

struct Asset {
    ages::Array<uint8_t> blob;
    GeometryView view = {};
    Vec3f points[Poly::kVerts];
    uint32_t indices[Poly::kTris * 3];
    uint32_t np = 0, ni = 0;
    void load()
    {
        EXPECT(geometry_blob_open(&g_host.api, blob.data(), blob.size(), view) == AGES_OK, "open");
        EXPECT(geometry_triangles(view, nullptr, nullptr, &np, &ni) == AGES_OK && np <= Poly::kVerts &&
                   ni <= Poly::kTris * 3,
               "size %u %u", np, ni);
        geometry_triangles(view, points, indices, &np, &ni);
    }
};

constexpr int kAssets = 24;
Asset* g_assets[3];   // hulls, meshes, height fields

void cook_assets()
{
    Rng rng;
    for (int k = 0; k < 3; ++k) {
        g_assets[k] = static_cast<Asset*>(malloc(sizeof(Asset) * kAssets));
        for (int i = 0; i < kAssets; ++i) {
            Asset& a = g_assets[k][i];
            ::new (static_cast<void*>(&a)) Asset();
            a.blob.init(host());
            if (k == 0) {
                Vec3f pts[10];
                const Vec3 half = rng.vec(5, 60);
                for (Vec3f& p : pts) {
                    const Vec3 u = rng.direction();
                    p = Vec3f(Vec3(u.x * half.x, u.y * half.y, u.z * half.z));
                }
                ConvexCookInput in = {pts, 10, -1, 2};
                EXPECT(cook_convex(&g_host.api, in, a.blob) == AGES_OK, "hull");
            } else if (k == 1) {
                Vec3f pts[9];
                for (int y = 0; y < 3; ++y) {
                    for (int x = 0; x < 3; ++x) {
                        pts[y * 3 + x] = Vec3f(Vec3(40.0 * x - 40, 40.0 * y - 40, rng.range(-20, 20)));
                    }
                }
                uint32_t idx[24];
                int n = 0;
                for (uint32_t y = 0; y < 2; ++y) {
                    for (uint32_t x = 0; x < 2; ++x) {
                        const uint32_t p = y * 3 + x, quad[6] = {p, p + 1, p + 4, p, p + 4, p + 3};
                        for (uint32_t j = 0; j < 6; ++j) idx[n++] = quad[j];
                    }
                }
                MeshCookInput in = {pts, 9, idx, 24, nullptr, 0};
                EXPECT(cook_mesh(&g_host.api, in, a.blob) == AGES_OK, "mesh");
            } else {
                float heights[9];
                for (float& h : heights) h = float(rng.range(-20, 20));
                HeightFieldCookInput in = {3, 3, heights, nullptr, 40, 40,
                                           Vec3(0, 1, 0), Vec3(1, 0, 0), Vec3(0, 0, 1), 0};
                EXPECT(cook_heightfield(&g_host.api, in, a.blob) == AGES_OK, "field");
            }
            a.load();
        }
    }
}

enum Target { kSphere, kBox, kCapsule, kConvex, kMesh, kField, kTargets };
const char* const kTargetNames[kTargets] = {"sphere", "box", "capsule", "convex", "mesh", "field"};
const char* const kQueryNames[3] = {"sphere", "box", "capsule"};

void make_scene(Rng& rng, int target, Scene& s)
{
    const Vec3 where = rng.vec(-100, 100);   // one draw per statement: same cases on every compiler
    s.tm = at(where, rng.rotation());
    s.count = 1;
    Piece& p = s.piece[0];
    p.round = false;
    p.r = 0;
    s.reach = 60;
    switch (target) {
    case kSphere: {
        const Vec3 c = rng.vec(-10, 10);
        const Real r = rng.range(5, 60);
        s.ref = test::sphere(r, c);
        p.round = true;
        p.a = p.b = s.tm.transform_position_no_scale(c);
        p.r = r;
        s.reach = r;
        break;
    }
    case kBox: {
        const Vec3 half = rng.vec(3, 60);
        s.ref = test::box(half);
        box_poly(half, s.tm, p.poly);
        break;
    }
    case kCapsule: {
        const Vec3 a = rng.vec(-40, 40), b = rng.vec(-40, 40);
        const Real r = rng.range(2, 30);
        s.ref = test::capsule(a, b, r);
        p.round = true;
        p.a = s.tm.transform_position_no_scale(a);
        p.b = s.tm.transform_position_no_scale(b);
        p.r = r;
        break;
    }
    default: {
        const Asset& a = g_assets[target - kConvex][rng.below(kAssets)];
        s.ref = GeomRef{};
        s.ref.type = a.view.type;
        s.ref.data = a.view.data;
        s.ref.scale = Vec3(1, 1, 1);
        if (rng.below(2)) {   // non-uniform, sometimes mirrored
            const Vec3 scale = rng.vec(0.5, 2);
            s.ref.scale = Vec3(rng.below(4) == 0 ? -scale.x : scale.x, scale.y, scale.z);
            s.ref.flags = kGeomFlagScaled;
        }
        Vec3 world[Poly::kVerts];
        for (uint32_t i = 0; i < a.np; ++i) {
            world[i] = s.tm.transform_position_no_scale(Vec3(a.points[i]) * s.ref.scale);
        }
        if (target == kConvex) {
            p.poly.nv = int(a.np);
            memcpy(static_cast<void*>(p.poly.v), world, sizeof(Vec3) * a.np);
            p.poly.nt = int(a.ni / 3);
            for (uint32_t i = 0; i < a.ni; ++i) p.poly.tri[i / 3][i % 3] = int(a.indices[i]);
            finish_normals(p.poly);
        } else {
            s.count = int(a.ni / 3);
            for (int t = 0; t < s.count; ++t) {
                Piece& tp = s.piece[t];
                tp.round = false;
                tp.r = 0;
                tp.poly.nv = 3;
                tp.poly.nt = 1;
                for (int c = 0; c < 3; ++c) {
                    tp.poly.v[c] = world[a.indices[t * 3 + c]];
                    tp.poly.tri[0][c] = c;
                }
                finish_normals(tp.poly);
            }
            // Aim at the middle of the patch (the height field starts at a corner).
            s.centre = Vec3();
            for (uint32_t i = 0; i < a.np; ++i) s.centre += world[i];
            s.centre = s.centre / Real(a.np);
            return;
        }
        break;
    }
    }
    s.centre = s.tm.translation;
}

void make_query(Rng& rng, int kind, const Vec3& position, Query& q)
{
    q.tm = at(position, rng.rotation());
    q.piece.round = kind != 1;
    if (kind == 0) {
        const Real r = rng.range(3, 30);
        q.ref = test::sphere(r);
        q.piece.a = q.piece.b = position;
        q.piece.r = r;
        q.size = r;
    } else if (kind == 1) {
        const Vec3 half = rng.vec(3, 30);
        q.ref = test::box(half);
        box_poly(half, q.tm, q.piece.poly);
        for (int i = 0; i < 3; ++i) {
            Vec3 e;
            e[i] = 1;
            q.axes[i] = q.tm.rotation.rotate_vector(e);
        }
        q.size = half.size();
    } else {
        const Vec3 a = rng.vec(-30, 30);
        const Real r = rng.range(2, 15);
        q.ref = test::capsule(a, -a, r);
        q.piece.a = q.tm.transform_position_no_scale(a);
        q.piece.b = q.tm.transform_position_no_scale(-a);
        q.piece.r = r;
        q.size = a.size() + r;
    }
}

struct Combined {
    Real sep0 = 1e300;
    bool any_loose = false, any_clear = false;
    Real loose = 1e300, clear = 1e300;
};

Combined combine(const Query& q, const Scene& s, const Vec3& dir, Real length)
{
    Combined c;
    for (int i = 0; i < s.count; ++i) {
        const Reference r = reference(q, s.piece[i], dir, length);
        c.sep0 = r.sep0 < c.sep0 ? r.sep0 : c.sep0;
        if (r.loose.any) {
            c.any_loose = true;
            c.loose = r.loose.time < c.loose ? r.loose.time : c.loose;
        }
        if (r.clear && r.exact.any) {
            c.any_clear = true;
            c.clear = r.exact.time < c.clear ? r.exact.time : c.clear;
        }
    }
    return c;
}

// Overlap of the query against the scene at time 0.
Real separation(const Query& q, const Scene& s)
{
    Real sep = 1e300;
    for (int i = 0; i < s.count; ++i) {
        const Reference r = reference(q, s.piece[i], Vec3(1, 0, 0), 0);
        sep = r.sep0 < sep ? r.sep0 : sep;
    }
    return sep;
}

Query moved(const Query& q, const Vec3& d)
{
    Query m = q;
    m.tm.translation += d;
    m.piece.a += d;
    m.piece.b += d;
    for (int i = 0; i < m.piece.poly.nv; ++i) m.piece.poly.v[i] += d;
    return m;
}

void check_overlap(Rng& rng, const Scene& s, int kind, const char* what, int i)
{
    Query q;
    const Vec3 aside = rng.direction();
    const Vec3 position = s.centre + aside * rng.range(0, s.reach + 30);
    make_query(rng, kind, position, q);
    const Real sep = separation(q, s);
    MTDInfo mtd = {};
    const bool hit = geom_overlap(s.ref, s.tm, q.ref, q.tm, 0, &mtd);
    EXPECT(hit == geom_overlap(s.ref, s.tm, q.ref, q.tm, 0, nullptr), "%s %d: MTD changes the answer", what, i);
    if (sep < -kTol) EXPECT(hit, "%s %d: missed an overlap of depth %g", what, i, -sep);
    if (sep > kTol) EXPECT(!hit, "%s %d: overlap reported %g cm apart", what, i, sep);
    if (!hit || sep >= -kClear) return;
    EXPECT(fabs(mtd.normal.size() - 1) < 1e-6 && mtd.penetration >= 0, "%s %d: MTD (%g)", what, i, mtd.penetration);
    const Query out = moved(q, mtd.normal * (mtd.penetration + kClear));
    const Real after = separation(out, s);
    if (s.count == 1) {
        EXPECT(after > -kClear, "%s %d: MTD of %g leaves depth %g", what, i, mtd.penetration, -after);
    } else {
        // One MTD answers the deepest triangle: it must clear that one, though the
        // move may push into others of a rough surface.
        int resolved = 0;
        for (int k = 0; k < s.count; ++k) {
            resolved += reference(q, s.piece[k], Vec3(1, 0, 0), 0).sep0 < -kClear &&
                        reference(out, s.piece[k], Vec3(1, 0, 0), 0).sep0 > -kClear;
        }
        EXPECT(resolved > 0, "%s %d: MTD of %g clears no triangle", what, i, mtd.penetration);
    }
}

void check_sweep(Rng& rng, const Scene& s, int kind, const char* what, int i)
{
    const Vec3 away = rng.direction();
    const Vec3 start = s.centre + away * rng.range(0.5 * s.reach, s.reach + 150);
    Query q;
    make_query(rng, kind, start, q);
    const Vec3 dir = (s.centre + rng.vec(-1, 1) * (s.reach + q.size) - start).get_safe_normal(0);
    const Real length = rng.range(10, 300);
    const Combined c = combine(q, s, dir, length);

    SweepHit hit = {};
    const bool mtd = i % 4 == 0;
    const bool found = geom_sweep(s.ref, s.tm, q.ref, q.tm, dir, length, 0, mtd, hit);
    if (c.sep0 < -kClear) {
        EXPECT(found, "%s %d: initial overlap missed", what, i);
        if (!found) return;
        if (!mtd) {
            EXPECT(hit.time == 0, "%s %d: initial overlap at time %g", what, i, hit.time);
        } else {
            EXPECT(hit.time < 0, "%s %d: initial depth %g", what, i, hit.time);
            if (s.count == 1) {
                const Query out = moved(q, hit.normal * (-hit.time + kClear));
                const Real after = separation(out, s);
                EXPECT(after > -kClear, "%s %d: sweep MTD of %g leaves depth %g", what, i, -hit.time, -after);
            }
        }
        return;
    }
    if (c.sep0 <= kTol) return;   // touching at the start
    if (!found) {
        EXPECT(!c.any_clear, "%s %d: missed a hit at %.6f (of %g)", what, i, c.clear, length);
        return;
    }
    EXPECT(c.any_loose, "%s %d: hit at %.6f where nothing comes within %g", what, i, hit.time, kTol);
    if (c.any_loose) EXPECT(hit.time >= c.loose - kTol, "%s %d: early: %.6f, first within reach %.6f", what, i, hit.time, c.loose);
    if (c.any_clear) EXPECT(hit.time <= c.clear + kTol, "%s %d: late: %.6f, reference %.6f", what, i, hit.time, c.clear);
    EXPECT(fabs(hit.normal.size() - 1) < 1e-6 && dot(hit.normal, dir) <= 1e-3, "%s %d: normal against %g", what, i,
           dot(hit.normal, dir));
}

void check_ray(Rng& rng, const Scene& s, const char* what, int i)
{
    const Vec3 away = rng.direction();
    const Vec3 start = s.centre + away * rng.range(0.5 * s.reach, s.reach + 150);
    const Vec3 dir = (s.centre + rng.vec(-1, 1) * s.reach - start).get_safe_normal(0);
    const Real length = rng.range(10, 400);
    const Real thickness = i % 5 == 0 ? rng.range(0.5, 5) : 0;

    Combined c;
    for (int k = 0; k < s.count; ++k) {
        const Piece& p = s.piece[k];
        Reference r;
        if (p.round || thickness > 0) {
            r = sweep_convex(
                [&](Real t) {
                    const Vec3 x = start + dir * t;
                    return (p.round ? segment_distance(x, x, p.a, p.b) - p.r : segment_poly(x, x, p.poly)) - thickness;
                },
                length);
        } else if (p.poly.nt > 1) {
            // Ray against the face planes, moved in and out by the tolerances.
            const auto clip = [&](Real e, First& out) {
                Real lo = 0, hi = length;
                for (int t = 0; t < p.poly.nt; ++t) {
                    const Real den = dot(p.poly.n[t], dir);
                    const Real dist = dot(p.poly.n[t], start - p.poly.v[p.poly.tri[t][0]]) - e;
                    if (fabs(den) < 1e-12) {
                        if (dist > 0) return;
                    } else if (den < 0) {
                        lo = -dist / den > lo ? -dist / den : lo;
                    } else {
                        hi = -dist / den < hi ? -dist / den : hi;
                    }
                }
                out.any = lo <= hi;
                out.time = lo;
            };
            First deep;
            clip(kTol, r.loose);
            clip(0, r.exact);
            clip(-kClear, deep);
            r.clear = deep.any;
            r.sep0 = r.exact.any && r.exact.time == 0 ? -1 : 1;
            if (deep.any && deep.time == 0) r.sep0 = -1;
        } else {
            const Vec3 a = p.poly.v[0], b = p.poly.v[1], cc = p.poly.v[2];
            const Vec3 n = cross(b - a, cc - a);
            const Real den = dot(n, dir);
            const Real t = fabs(den) > 1e-12 ? dot(n, a - start) / den : -1;
            if (t >= 0 && t <= length) {
                const Vec3 x = start + dir * t;
                const Real d = point_triangle(x, a, b, cc);
                const Real area = n.size();
                const Real inner = dot(cross(b - a, x - a), n) / (area * (b - a).size());
                const Real inner2 = dot(cross(cc - b, x - b), n) / (area * (cc - b).size());
                const Real inner3 = dot(cross(a - cc, x - cc), n) / (area * (a - cc).size());
                if (d <= kTol) {
                    r.loose.any = r.exact.any = true;
                    r.loose.time = r.exact.time = t;
                    r.clear = inner > kTol && inner2 > kTol && inner3 > kTol && fabs(den) > 1e-3 * area;
                }
            }
            r.sep0 = 1;
        }
        c.sep0 = r.sep0 < c.sep0 ? r.sep0 : c.sep0;
        if (r.loose.any) {
            c.any_loose = true;
            c.loose = r.loose.time < c.loose ? r.loose.time : c.loose;
        }
        if (r.clear && r.exact.any) {
            c.any_clear = true;
            c.clear = r.exact.time < c.clear ? r.exact.time : c.clear;
        }
    }

    const Vec3 local_start = s.tm.rotation.unrotate_vector(start - s.tm.translation);
    const Vec3 local_dir = s.tm.rotation.unrotate_vector(dir);
    RayHit hit = {};
    const bool found = geom_raycast(s.ref, local_start, local_dir, length, thickness, hit);
    if (c.sep0 < -kClear) {
        EXPECT(found && hit.time == 0, "%s %d: ray starting inside: %d %g", what, i, int(found), hit.time);
        return;
    }
    if (c.sep0 <= kTol) return;
    if (!found) {
        EXPECT(!c.any_clear, "%s %d: ray missed a hit at %.6f (of %g, thickness %g)", what, i, c.clear, length,
               thickness);
        return;
    }
    EXPECT(c.any_loose, "%s %d: ray hit at %.6f where nothing is (thickness %g)", what, i, hit.time, thickness);
    if (c.any_loose) EXPECT(hit.time >= c.loose - kTol, "%s %d: ray early: %.6f, %.6f", what, i, hit.time, c.loose);
    if (c.any_clear) EXPECT(hit.time <= c.clear + kTol, "%s %d: ray late: %.6f, %.6f", what, i, hit.time, c.clear);
    EXPECT(fabs(hit.normal.size() - 1) < 1e-6 && dot(hit.normal, local_dir) <= 1e-3, "%s %d: ray normal against %g",
           what, i, dot(hit.normal, local_dir));
    // The reported point is on the surface.
    const Vec3 x = s.tm.transform_position_no_scale(hit.position);
    Real surface = 1e300;
    for (int k = 0; k < s.count; ++k) {
        const Piece& p = s.piece[k];
        Real d;
        if (p.round) {
            d = fabs(segment_distance(x, x, p.a, p.b) - p.r);
        } else {
            d = 1e300;
            for (int t = 0; t < p.poly.nt; ++t) {
                const Real v = point_triangle(x, p.poly.v[p.poly.tri[t][0]], p.poly.v[p.poly.tri[t][1]],
                                              p.poly.v[p.poly.tri[t][2]]);
                d = v < d ? v : d;
            }
        }
        surface = d < surface ? d : surface;
    }
    EXPECT(surface <= 2 * kTol, "%s %d: hit point %g off the surface", what, i, surface);
}

// A sweep straight down that catches a stair's edge from beside it: the contact
// normal leans past 45 degrees, and face_normal must still be the tread's.
void check_stair_edge()
{
    ages::Array<uint8_t> mesh_blob(host()), hull_blob(host());
    // Tread (z = 0, x < 0) and riser (x = 0, z < 0), as a mesh in both face orders.
    const Vec3f pts[6] = {Vec3f(Vec3(-100, -100, 0)), Vec3f(Vec3(0, -100, 0)),    Vec3f(Vec3(0, 100, 0)),
                          Vec3f(Vec3(-100, 100, 0)),  Vec3f(Vec3(0, -100, -100)), Vec3f(Vec3(0, 100, -100))};
    const uint32_t tread_first[12] = {0, 1, 2, 0, 2, 3, 4, 5, 2, 4, 2, 1};
    const uint32_t riser_first[12] = {4, 5, 2, 4, 2, 1, 0, 1, 2, 0, 2, 3};
    Vec3f box[8];
    for (int i = 0; i < 8; ++i) box[i] = Vec3f(Vec3(i & 1 ? 0 : -100, i & 2 ? 100 : -100, i & 4 ? 0 : -100));
    ConvexCookInput hull_in = {box, 8, -1, 0};
    EXPECT(cook_convex(&g_host.api, hull_in, hull_blob) == AGES_OK, "stair hull");

    const Rotation3 yaw = Rotation3::from_axis_angle(Vec3(0, 0, 1), 0.7);
    for (int target = 0; target < 4; ++target) {
        GeometryView view = {};
        GeomRef g = {};
        Vec3 origin;
        if (target == 0) {
            g = test::box(Vec3(50, 100, 50));
            origin = yaw.rotate_vector(Vec3(-50, 0, -50));
        } else if (target == 1) {
            EXPECT(geometry_blob_open(&g_host.api, hull_blob.data(), hull_blob.size(), view) == AGES_OK, "open");
        } else {
            MeshCookInput in = {pts, 6, target == 2 ? tread_first : riser_first, 12, nullptr, 0};
            EXPECT(cook_mesh(&g_host.api, in, mesh_blob) == AGES_OK, "stair mesh");
            EXPECT(geometry_blob_open(&g_host.api, mesh_blob.data(), mesh_blob.size(), view) == AGES_OK, "open");
        }
        if (target > 0) {
            g.type = view.type;
            g.data = view.data;
            g.scale = Vec3(1, 1, 1);
        }
        const RigidTransform3 tm = at(origin, yaw);
        const GeomRef movers[2] = {test::sphere(10), test::capsule(Vec3(0, 0, -20), Vec3(0, 0, 20), 10)};
        for (int m = 0; m < 2; ++m) {
            const Vec3 start = yaw.rotate_vector(Vec3(8, 3, 100));
            SweepHit hit = {};
            const bool found = geom_sweep(g, tm, movers[m], at(start), Vec3(0, 0, -1), 200, 0, false, hit);
            EXPECT(found, "stair %d/%d: no hit", target, m);
            EXPECT(fabs(hit.normal.z - 0.6) < 1e-3, "stair %d/%d: contact normal z %g", target, m, hit.normal.z);
            EXPECT((hit.face_normal - Vec3(0, 0, 1)).size() < 1e-6, "stair %d/%d: face normal %g %g %g", target, m,
                   hit.face_normal.x, hit.face_normal.y, hit.face_normal.z);
        }
        // A level sweep into the riser still reports the riser.
        SweepHit hit = {};
        const Vec3 into = yaw.rotate_vector(Vec3(-1, 0, 0));
        EXPECT(geom_sweep(g, tm, test::sphere(10), at(yaw.rotate_vector(Vec3(60, 3, -5))), into, 100, 0, false, hit),
               "riser %d", target);
        EXPECT((hit.face_normal - yaw.rotate_vector(Vec3(1, 0, 0))).size() < 1e-6, "riser %d: face normal", target);
    }
}

}  // namespace

int main(int argc, char** argv)
{
    const char* env = getenv("AGES_PHYS_QUERY_CASES");
    const int cases = env ? atoi(env) : 500;
    const int only = argc > 1 ? atoi(argv[1]) : -1;   // one target, to split a long run
    cook_assets();
    check_stair_edge();
    char what[64];
    static Scene s;
    for (int target = 0; target < kTargets; ++target) {
        if (only >= 0 && target != only) continue;
        Rng rng;
        rng.state += uint64_t(target) * 7919;
        snprintf(what, sizeof what, "ray %s", kTargetNames[target]);
        for (int i = 0; i < cases; ++i) {
            if (i % 8 == 0) make_scene(rng, target, s);
            check_ray(rng, s, what, i);
        }
        for (int kind = 0; kind < 3; ++kind) {
            snprintf(what, sizeof what, "overlap %s on %s", kQueryNames[kind], kTargetNames[target]);
            for (int i = 0; i < cases; ++i) {
                if (i % 8 == 0) make_scene(rng, target, s);
                check_overlap(rng, s, kind, what, i);
            }
            snprintf(what, sizeof what, "sweep %s on %s", kQueryNames[kind], kTargetNames[target]);
            for (int i = 0; i < cases; ++i) {
                if (i % 8 == 0) make_scene(rng, target, s);
                check_sweep(rng, s, kind, what, i);
            }
        }
        fprintf(stderr, "%s done, %d failures so far\n", kTargetNames[target], test::g_failures);
    }
    for (int k = 0; k < 3; ++k) {
        for (int i = 0; i < kAssets; ++i) g_assets[k][i].~Asset();
        free(g_assets[k]);
    }
    EXPECT(g_host.live == 0, "%ld allocations leaked", g_host.live);
    printf("%d cases per combination\n", cases);
    return test::finish("ages_phys_core_queries");
}
