// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/CollisionConvexMesh.h (FConvexBuilder:
//           SuggestEpsilon, IsPlanarShape, BuildInitialHull, StealConflictList, BuildHorizon, AddVertex,
//           MergeFaces, MergeColinearEdges, SortFaceVerticesCCW);
//           Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/CollisionConvexMesh.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: quickhull over indexed triangles with neighbour links instead of a pooled
// pointer half-edge mesh; the globally furthest outside point is added next, so the
// 255-vertex limit gives an even approximation. A merged face is the boundary of its
// triangles (not a 2D hull of their vertices), so faces always share their edges.

#include "hull.hpp"

#include <float.h>

#include "systems/phys/common/dmath64.hpp"

namespace ages {
namespace phys {
namespace core {
namespace {

constexpr uint32_t kMaxVertices = 255;
constexpr Real kOutsideEpsilon = Real(1e-4);     // conflict-list threshold
constexpr Real kSliverEpsilon = Real(1e-4);      // squared edge cross product
constexpr Real kNormalThreshold = Real(1e-4);    // MergeFaces
constexpr Real kPrismInflation = Real(0.1);      // TriQuadPrismInflation

struct Tri {
    int32_t v[3];
    int32_t adj[3];      // across edge v[i] -> v[(i+1)%3]
    Vec3 n;
    Real d;
    int32_t conflict;    // head of the point list
    int32_t far_point;
    Real far_distance;
    int32_t mark;
    uint8_t alive;
};

struct Builder {
    Array<Vec3> p;
    Array<int32_t> next;    // conflict list links
    Array<Tri> tris;
    Array<int32_t> start_of;
    Array<int32_t> visible, horizon, orphans, stack;
    Real horizon_epsilon = 0;

    explicit Builder(Host h) : p(h), next(h), tris(h), start_of(h), visible(h), horizon(h), orphans(h), stack(h) {}

    Real distance(const Tri& t, int32_t i) const { return Vec3::dot(t.n, p[uint32_t(i)]) - t.d; }

    bool add_tri(int32_t a, int32_t b, int32_t c)
    {
        Tri t = {};
        t.v[0] = a;
        t.v[1] = b;
        t.v[2] = c;
        t.adj[0] = t.adj[1] = t.adj[2] = kIndexNone;
        t.n = Vec3::cross(p[uint32_t(b)] - p[uint32_t(a)], p[uint32_t(c)] - p[uint32_t(a)]).get_safe_normal(0);
        t.d = Vec3::dot(t.n, p[uint32_t(a)]);
        t.conflict = kIndexNone;
        t.far_point = kIndexNone;
        t.alive = 1;
        return tris.push(t);
    }
    // Give a point to the first face of [from, end) it is furthest outside of.
    void assign(int32_t point, uint32_t from)
    {
        Real best = kOutsideEpsilon;
        int32_t face = kIndexNone;
        for (uint32_t f = from; f < tris.size(); ++f) {
            const Real d = distance(tris[f], point);
            if (d > best) {
                best = d;
                face = int32_t(f);
            }
        }
        if (face == kIndexNone) return;
        Tri& t = tris[uint32_t(face)];
        next[uint32_t(point)] = t.conflict;
        t.conflict = point;
        if (t.far_point == kIndexNone || best > t.far_distance ||
            (best == t.far_distance && point < t.far_point)) {
            t.far_point = point;
            t.far_distance = best;
        }
    }

    ages_result initial_hull()
    {
        const int32_t n = int32_t(p.size());
        int32_t a = 0, b = 0;
        for (int32_t i = 1; i < n; ++i) {
            if (p[uint32_t(i)].x < p[uint32_t(a)].x) a = i;
            if (p[uint32_t(i)].x > p[uint32_t(b)].x) b = i;
        }
        // All points in one x plane: fall back to the furthest point from the first.
        if (a == b || (p[uint32_t(a)] - p[uint32_t(b)]).size_squared() < kOutsideEpsilon) {
            a = 0;
            b = 0;
            for (int32_t i = 1; i < n; ++i) {
                if ((p[uint32_t(i)] - p[0]).size_squared() > (p[uint32_t(b)] - p[0]).size_squared()) b = i;
            }
        }
        const Vec3 pa = p[uint32_t(a)];
        const Vec3 ab = p[uint32_t(b)] - pa;
        if (ab.size_squared() < kOutsideEpsilon) return AGES_ERR_INVALID_ARG;
        int32_t c = kIndexNone;
        Real max_tri = kOutsideEpsilon;
        for (int32_t i = 0; i < n; ++i) {
            const Real s = Vec3::cross(ab, p[uint32_t(i)] - pa).size_squared();
            if (i != a && i != b && s > max_tri) {
                max_tri = s;
                c = i;
            }
        }
        if (c == kIndexNone) return AGES_ERR_INVALID_ARG;
        const Vec3 normal = Vec3::cross(ab, p[uint32_t(c)] - pa).get_safe_normal(0);
        Real pos = kOutsideEpsilon, neg = kOutsideEpsilon;
        int32_t pos_d = kIndexNone, neg_d = kIndexNone;
        for (int32_t i = 0; i < n; ++i) {
            const Real d = Vec3::dot(p[uint32_t(i)] - pa, normal);
            if (d > pos) {
                pos = d;
                pos_d = i;
            }
            if (-d > neg) {
                neg = -d;
                neg_d = i;
            }
        }
        if (pos_d == kIndexNone && neg_d == kIndexNone) return AGES_ERR_INVALID_ARG;
        int32_t d = pos_d;
        // Wind (a, b, c) so d lies behind it.
        if (neg_d != kIndexNone && (pos_d == kIndexNone || !(neg < pos))) {
            d = neg_d;
        } else {
            const int32_t t = b;
            b = c;
            c = t;
        }
        if (!add_tri(a, b, c) || !add_tri(a, d, b) || !add_tri(b, d, c) || !add_tri(c, d, a)) {
            return AGES_ERR_OUT_OF_MEMORY;
        }
        const int32_t adj[4][3] = {{1, 2, 3}, {3, 2, 0}, {1, 3, 0}, {2, 1, 0}};
        for (int32_t f = 0; f < 4; ++f) {
            for (int32_t e = 0; e < 3; ++e) tris[uint32_t(f)].adj[e] = adj[f][e];
        }
        for (int32_t i = 0; i < n; ++i) {
            if (i != a && i != b && i != c && i != d) assign(i, 0);
        }
        return AGES_OK;
    }

    // False when the point was dropped (numerically inconsistent horizon).
    bool add_point(int32_t face, int32_t point, int32_t stamp, bool& out_of_memory)
    {
        const Vec3 v = p[uint32_t(point)];
        visible.clear();
        horizon.clear();
        stack.clear();
        tris[uint32_t(face)].mark = stamp;
        bool ok = stack.push(face) && visible.push(face);
        while (ok && !stack.empty()) {
            const int32_t f = stack.back();
            stack.pop();
            for (int32_t e = 0; e < 3; ++e) {
                const int32_t g = tris[uint32_t(f)].adj[e];
                Tri& t = tris[uint32_t(g)];
                if (t.mark == stamp) continue;
                if (Vec3::dot(t.n, v) - t.d > horizon_epsilon) {
                    t.mark = stamp;
                    ok = stack.push(g) && visible.push(g);
                }
            }
        }
        for (uint32_t i = 0; ok && i < visible.size(); ++i) {
            const Tri& t = tris[uint32_t(visible[i])];
            for (int32_t e = 0; e < 3; ++e) {
                if (tris[uint32_t(t.adj[e])].mark != stamp) ok = horizon.push(visible[i] * 3 + e);
            }
        }
        if (!ok) {
            out_of_memory = true;
            return false;
        }
        // The horizon must be one simple loop, and every new face must have area.
        for (uint32_t i = 0; i < horizon.size(); ++i) {
            const Tri& t = tris[uint32_t(horizon[i] / 3)];
            const int32_t e = horizon[i] % 3;
            const int32_t a = t.v[e], b = t.v[(e + 1) % 3];
            if (start_of[uint32_t(a)] != kIndexNone ||
                Vec3::cross(p[uint32_t(b)] - p[uint32_t(a)], v - p[uint32_t(a)]).size_squared() < kSliverEpsilon * 1e-8) {
                for (uint32_t k = 0; k < i; ++k) {
                    const Tri& u = tris[uint32_t(horizon[k] / 3)];
                    start_of[uint32_t(u.v[horizon[k] % 3])] = kIndexNone;
                }
                return false;
            }
            start_of[uint32_t(a)] = int32_t(tris.size() + i);
        }
        for (uint32_t i = 0; i < horizon.size(); ++i) {
            const Tri& t = tris[uint32_t(horizon[i] / 3)];
            if (start_of[uint32_t(t.v[(horizon[i] % 3 + 1) % 3])] == kIndexNone) {   // open loop
                for (uint32_t k = 0; k < horizon.size(); ++k) {
                    const Tri& u = tris[uint32_t(horizon[k] / 3)];
                    start_of[uint32_t(u.v[horizon[k] % 3])] = kIndexNone;
                }
                return false;
            }
        }
        const uint32_t first = tris.size();
        const uint32_t count = horizon.size();
        for (uint32_t i = 0; i < count; ++i) {
            const int32_t f = horizon[i] / 3, e = horizon[i] % 3;
            const int32_t a = tris[uint32_t(f)].v[e], b = tris[uint32_t(f)].v[(e + 1) % 3];
            const int32_t outside = tris[uint32_t(f)].adj[e];
            if (!add_tri(a, b, point)) {
                out_of_memory = true;
                return false;
            }
            tris[first + i].adj[0] = outside;
            for (int32_t k = 0; k < 3; ++k) {
                Tri& o = tris[uint32_t(outside)];
                if (o.v[k] == b && o.v[(k + 1) % 3] == a) o.adj[k] = int32_t(first + i);
            }
        }
        for (uint32_t i = 0; i < count; ++i) {
            Tri& t = tris[first + i];
            const int32_t follow = start_of[uint32_t(t.v[1])];
            t.adj[1] = follow;                              // edge b -> point
            tris[uint32_t(follow)].adj[2] = int32_t(first + i);  // edge point -> b
        }
        for (uint32_t i = 0; i < count; ++i) start_of[uint32_t(tris[first + i].v[0])] = kIndexNone;

        orphans.clear();
        for (uint32_t i = 0; i < visible.size(); ++i) {
            Tri& t = tris[uint32_t(visible[i])];
            for (int32_t q = t.conflict; q != kIndexNone; q = next[uint32_t(q)]) {
                if (q != point && !orphans.push(q)) out_of_memory = true;
            }
            t.conflict = kIndexNone;
            t.alive = 0;
        }
        for (uint32_t i = 0; i < orphans.size(); ++i) assign(orphans[i], first);
        return true;
    }

    uint32_t live_faces() const
    {
        uint32_t n = 0;
        for (const Tri& t : tris) n += t.alive;
        return n;
    }

    // Drop the furthest point of a face without adding it.
    void drop_far_point(uint32_t f)
    {
        Tri& t = tris[f];
        const int32_t dropped = t.far_point;
        int32_t head = t.conflict;
        t.conflict = kIndexNone;
        t.far_point = kIndexNone;
        t.far_distance = 0;
        for (int32_t q = head; q != kIndexNone;) {
            const int32_t following = next[uint32_t(q)];
            if (q != dropped) {
                next[uint32_t(q)] = t.conflict;
                t.conflict = q;
                const Real d = distance(t, q);
                if (t.far_point == kIndexNone || d > t.far_distance || (d == t.far_distance && q < t.far_point)) {
                    t.far_point = q;
                    t.far_distance = d;
                }
            }
            q = following;
        }
    }

    ages_result run()
    {
        const ages_result r = initial_hull();
        if (r != AGES_OK) return r;
        int32_t stamp = 0;
        for (;;) {
            // Live triangles F = 2V - 4.
            if (live_faces() / 2 + 2 >= kMaxVertices) break;
            int32_t best = kIndexNone;
            for (uint32_t f = 0; f < tris.size(); ++f) {
                const Tri& t = tris[f];
                if (t.alive && t.far_point != kIndexNone &&
                    (best == kIndexNone || t.far_distance > tris[uint32_t(best)].far_distance)) {
                    best = int32_t(f);
                }
            }
            if (best == kIndexNone) break;
            bool oom = false;
            if (!add_point(best, tris[uint32_t(best)].far_point, ++stamp, oom)) {
                if (oom) return AGES_ERR_OUT_OF_MEMORY;
                drop_far_point(uint32_t(best));
            }
            if (oom) return AGES_ERR_OUT_OF_MEMORY;
        }
        return AGES_OK;
    }
};

constexpr Real kColinearCos = Real(1e-6);   // MergeColinearEdges: 1 - cos(angle)
constexpr Real kDent = Real(1e-3);          // a face may be this concave, cm

// Merged polygons as one list: face f is loop[first[f] .. first[f + 1]).
struct Faces {
    Array<int32_t> loop, first;
    Array<Vec3> normal;
    explicit Faces(Host h) : loop(h), first(h), normal(h) {}
};

enum class Merge { Ok, Retry, OutOfMemory };

// MergeFaces: grow each group of near-coplanar triangles from a seed (so the
// tolerance does not accumulate) and take the group's boundary as the face. Interior
// vertices drop out and every edge stays shared by exactly two faces. Retry when a
// group's outline is not one convex loop.
Merge merge_faces(Builder& b, Host host, Real merge_distance, Faces& out)
{
    const uint32_t n = b.p.size();
    Array<int32_t> group(host), members(host), stack(host), after(host), face(host);
    if (!group.resize(b.tris.size()) || !after.resize(n)) return Merge::OutOfMemory;
    for (uint32_t i = 0; i < group.size(); ++i) group[i] = kIndexNone;
    for (uint32_t i = 0; i < n; ++i) after[i] = kIndexNone;
    out.loop.clear();
    out.first.clear();
    out.normal.clear();

    for (uint32_t seed = 0; seed < b.tris.size(); ++seed) {
        if (!b.tris[seed].alive || group[seed] != kIndexNone) continue;
        const Tri s = b.tris[seed];
        members.clear();
        stack.clear();
        group[seed] = int32_t(seed);
        bool ok = stack.push(int32_t(seed));
        Vec3 area_normal;
        while (ok && !stack.empty()) {
            const int32_t f = stack.back();
            stack.pop();
            ok = members.push(f);
            const Tri& t = b.tris[uint32_t(f)];
            area_normal += Vec3::cross(b.p[uint32_t(t.v[1])] - b.p[uint32_t(t.v[0])],
                                       b.p[uint32_t(t.v[2])] - b.p[uint32_t(t.v[0])]);
            for (int32_t e = 0; ok && e < 3; ++e) {
                const int32_t g = t.adj[e];
                if (group[uint32_t(g)] != kIndexNone) continue;
                const Tri& u = b.tris[uint32_t(g)];
                if (!(Vec3::dot(s.n, u.n) > 1 - kNormalThreshold)) continue;
                bool near = true;
                for (int32_t k = 0; k < 3; ++k) near = near && dm::abs(b.distance(s, u.v[k])) <= merge_distance;
                if (!near) continue;
                group[uint32_t(g)] = int32_t(seed);
                ok = stack.push(g);
            }
        }
        if (!ok) return Merge::OutOfMemory;
        const Vec3 normal = area_normal.get_safe_normal(0);

        // Boundary edges, as "vertex -> next vertex".
        int32_t start = kIndexNone;
        uint32_t edges = 0;
        bool simple = true;
        for (uint32_t i = 0; i < members.size(); ++i) {
            const Tri& t = b.tris[uint32_t(members[i])];
            for (int32_t e = 0; e < 3; ++e) {
                if (group[uint32_t(t.adj[e])] == int32_t(seed)) continue;
                const int32_t v = t.v[e];
                simple = simple && after[uint32_t(v)] == kIndexNone;
                after[uint32_t(v)] = t.v[(e + 1) % 3];
                if (start == kIndexNone || v < start) start = v;
                ++edges;
            }
        }
        face.clear();
        for (int32_t v = start; ok && v != kIndexNone && after[uint32_t(v)] != kIndexNone;) {
            ok = face.push(v);
            const int32_t following = after[uint32_t(v)];
            after[uint32_t(v)] = kIndexNone;
            v = following;
        }
        if (!ok) return Merge::OutOfMemory;
        simple = simple && face.size() == edges && edges >= 3;
        for (uint32_t i = 0; simple && i < face.size(); ++i) {
            const Vec3 p0 = b.p[uint32_t(face[i])], p1 = b.p[uint32_t(face[(i + 1) % face.size()])],
                       p2 = b.p[uint32_t(face[(i + 2) % face.size()])];
            const Vec3 chord = p2 - p0;
            simple = Vec3::dot(Vec3::cross(p1 - p0, p2 - p1), normal) >= -kDent * chord.size();
        }
        if (!simple) return Merge::Retry;
        if (!out.first.push(int32_t(out.loop.size())) || !out.normal.push(normal) ||
            !out.loop.append(face.data(), face.size())) {
            return Merge::OutOfMemory;
        }
    }
    return out.first.push(int32_t(out.loop.size())) ? Merge::Ok : Merge::OutOfMemory;
}

// MergeColinearEdges: drop a vertex only when every face through it runs straight
// there, so neighbouring faces keep matching edges.
bool remove_colinear(Builder& b, Host host, Faces& faces)
{
    Array<uint8_t> needed(host);
    if (!needed.resize(b.p.size())) return false;
    for (uint32_t f = 0; f < faces.normal.size(); ++f) {
        const int32_t first = faces.first[f], count = faces.first[f + 1] - first;
        for (int32_t i = 0; i < count; ++i) {
            const int32_t v0 = faces.loop[uint32_t(first + i)], v1 = faces.loop[uint32_t(first + (i + 1) % count)],
                          v2 = faces.loop[uint32_t(first + (i + 2) % count)];
            const Vec3 e0 = (b.p[uint32_t(v1)] - b.p[uint32_t(v0)]).get_safe_normal(0);
            const Vec3 e1 = (b.p[uint32_t(v2)] - b.p[uint32_t(v1)]).get_safe_normal(0);
            if (Vec3::dot(e0, e1) < 1 - kColinearCos) needed[uint32_t(v1)] = 1;
        }
    }
    uint32_t out = 0;
    int32_t begin = 0;
    for (uint32_t f = 0; f < faces.normal.size(); ++f) {
        const int32_t end = faces.first[f + 1];
        faces.first[f] = int32_t(out);
        for (int32_t i = begin; i < end; ++i) {
            const int32_t v = faces.loop[uint32_t(i)];
            if (needed[uint32_t(v)]) faces.loop[out++] = v;
        }
        begin = end;
        if (int32_t(out) - faces.first[f] < 3) return false;
    }
    faces.first[faces.normal.size()] = int32_t(out);
    return faces.loop.resize(out);
}

}  // namespace

ages_result build_hull(Host host, const Vec3f* points, uint32_t count, Real merge_distance, Hull& out)
{
    if (!points || count < 3) return AGES_ERR_INVALID_ARG;
    Builder b(host);
    if (!b.p.reserve(count)) return AGES_ERR_OUT_OF_MEMORY;
    Vec3 max_abs;
    for (uint32_t i = 0; i < count; ++i) {
        const Vec3 v(points[i]);
        for (int32_t k = 0; k < 3; ++k) {
            if (!(dm::abs(v[k]) <= Real(1e8))) return AGES_ERR_INVALID_ARG;
            if (dm::abs(v[k]) > max_abs[k]) max_abs[k] = dm::abs(v[k]);
        }
        b.p.push(v);
    }
    b.horizon_epsilon = 3 * (max_abs.x + max_abs.y + max_abs.z) * Real(FLT_EPSILON);

    // IsPlanarShape: a flat point set is thickened into a prism.
    {
        Vec3 normal;
        Real best = 0;
        uint32_t far = 0;
        for (uint32_t i = 1; i < count; ++i) {
            if ((b.p[i] - b.p[0]).size_squared() > (b.p[far] - b.p[0]).size_squared()) far = i;
        }
        for (uint32_t i = 1; i < count; ++i) {
            const Vec3 c = Vec3::cross(b.p[far] - b.p[0], b.p[i] - b.p[0]);
            if (c.size_squared() > best) {
                best = c.size_squared();
                normal = c;
            }
        }
        if (!(best > kSliverEpsilon)) return AGES_ERR_INVALID_ARG;
        normal = normal.get_safe_normal(0);
        bool planar = true;
        for (uint32_t i = 1; i < count && planar; ++i) {
            planar = dm::abs(Vec3::dot(b.p[i] - b.p[0], normal)) < kPrismInflation;
        }
        if (planar) {
            if (!b.p.reserve(count * 2)) return AGES_ERR_OUT_OF_MEMORY;
            for (uint32_t i = 0; i < count; ++i) b.p.push(b.p[i] + normal * kPrismInflation);
        }
    }
    const uint32_t n = b.p.size();
    if (!b.next.resize(n) || !b.start_of.resize(n)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < n; ++i) b.start_of[i] = kIndexNone;
    const ages_result r = b.run();
    if (r != AGES_OK) return r;

    // Mass is taken from the triangle hull, before any face is merged (FConvex).
    out.triangle_corners.clear();
    for (const Tri& t : b.tris) {
        if (!t.alive) continue;
        for (int32_t k = 0; k < 3; ++k) {
            if (!out.triangle_corners.push(Vec3f(b.p[uint32_t(t.v[k])]))) return AGES_ERR_OUT_OF_MEMORY;
        }
    }

    // Merge, tightening the distance if a merged outline is not convex. A distance
    // below zero keeps the triangles, which always works.
    Faces faces(host);
    const Real distances[4] = {merge_distance, merge_distance / 10, Real(1e-3), Real(-1)};
    Merge merged = Merge::Retry;
    for (int32_t i = 0; i < 4 && merged == Merge::Retry; ++i) {
        merged = merge_faces(b, host, distances[i], faces);
    }
    if (merged == Merge::OutOfMemory) return AGES_ERR_OUT_OF_MEMORY;
    if (merged != Merge::Ok) return AGES_ERR_INTERNAL;
    if (faces.normal.size() < 4) return AGES_ERR_INVALID_ARG;
    if (!remove_colinear(b, host, faces)) return AGES_ERR_INVALID_ARG;

    // Number the surviving vertices in input order and write the faces.
    out.vertices.clear();
    out.planes.clear();
    out.faces.clear();
    out.indices.clear();
    out.vertex_planes.clear();
    Array<int32_t> vertex_id(host);
    if (!vertex_id.resize(n)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < n; ++i) vertex_id[i] = kIndexNone;
    for (uint32_t i = 0; i < faces.loop.size(); ++i) vertex_id[uint32_t(faces.loop[i])] = 0;
    for (uint32_t i = 0; i < n; ++i) {
        if (vertex_id[i] == kIndexNone) continue;
        if (out.vertices.size() >= kMaxVertices) return AGES_ERR_INTERNAL;
        vertex_id[i] = int32_t(out.vertices.size());
        if (!out.vertices.push(Vec3f(b.p[i]))) return AGES_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t f = 0; f < faces.normal.size(); ++f) {
        ConvexFace face;
        face.first = uint16_t(out.indices.size());
        face.count = uint16_t(faces.first[f + 1] - faces.first[f]);
        for (int32_t i = faces.first[f]; i < faces.first[f + 1]; ++i) {
            if (!out.indices.push(uint8_t(vertex_id[uint32_t(faces.loop[uint32_t(i)])]))) return AGES_ERR_OUT_OF_MEMORY;
        }
        // Push the plane out to the furthest hull vertex, so merging never cuts one off.
        ConvexPlane plane;
        plane.n = Vec3f(faces.normal[f]);
        const Vec3 normal(plane.n);
        Real d = -DBL_MAX;
        for (const Vec3f& q : out.vertices) {
            const Real s = Vec3::dot(normal, Vec3(q));
            if (s > d) d = s;
        }
        plane.d = RealSingle(d);
        if (!out.faces.push(face) || !out.planes.push(plane)) return AGES_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t v = 0; v < out.vertices.size(); ++v) {
        uint8_t planes[3] = {0, 0, 0};
        uint32_t found = 0;
        for (uint32_t f = 0; f < out.faces.size() && found < 3; ++f) {
            const ConvexFace face = out.faces[f];
            for (uint32_t i = face.first; i < uint32_t(face.first) + face.count; ++i) {
                if (out.indices[i] == v) {
                    planes[found++] = uint8_t(f);
                    break;
                }
            }
        }
        for (uint32_t k = found; k < 3; ++k) planes[k] = planes[0];
        if (!out.vertex_planes.append(planes, 3)) return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

}  // namespace core
}  // namespace phys
}  // namespace ages
