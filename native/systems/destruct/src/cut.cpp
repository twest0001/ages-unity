// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Cutting closed meshes of any shape by planes. A cut keeps the polygons (or the
// parts of them) on one side, then closes the boundary it leaves: the open edges,
// reversed, form loops in the plane; each outer loop and the holes inside it are
// triangulated by ear clipping. Positions are matched exactly, so the cut point on
// an edge is computed from the edge's endpoints in a fixed order and both faces
// that share the edge get the same point. After cutting, a piece can fall apart
// into islands; islands() groups its polygons into solids and gives every cavity
// (an inward-facing shell) to the solid around it.
#include "builder_internal.hpp"

namespace ages::destruct::build {

namespace {

bool pos_less(const D3& a, const D3& c)
{
    return a.x < c.x || (a.x == c.x && (a.y < c.y || (a.y == c.y && a.z < c.z))); // AGES-AXIS-OK: lexicographic order
}
bool pos_equal(const D3& a, const D3& c) { return a.x == c.x && a.y == c.y && a.z == c.z; } // AGES-AXIS-OK: identity

// Ids shared by vertices at the same position. `rep` gets one vertex per id.
bool vertex_ids(Host host, const Array<Vtx>& verts, Array<uint32_t>* id, Array<uint32_t>* rep)
{
    Array<uint32_t> order(host);
    const uint32_t n = verts.size();
    if (!order.resize(n) || !id->resize(n)) return false;
    rep->clear();
    for (uint32_t i = 0; i < n; ++i) order[i] = i;
    sort(order.data(), n, [&](uint32_t a, uint32_t c) {
        return pos_less(verts[a].p, verts[c].p) || (pos_equal(verts[a].p, verts[c].p) && a < c);
    });
    for (uint32_t i = 0; i < n; ++i) {
        if (!i || !pos_equal(verts[order[i]].p, verts[order[i - 1]].p))
            if (!rep->push(order[i])) return false;
        (*id)[order[i]] = rep->size() - 1;
    }
    return true;
}

D3 newell(const Vtx* v, uint32_t count)
{
    D3 n{0, 0, 0};
    for (uint32_t i = 0; i < count; ++i) n = add(n, cross(v[i].p, v[(i + 1) % count].p));
    return n;
}

// The point where the plane crosses edge (a, c): the same for (c, a).
Vtx crossing(const Vtx& a, double da, const Vtx& c, double dc)
{
    const bool swap = pos_less(c.p, a.p);
    const Vtx& p = swap ? c : a;
    const Vtx& q = swap ? a : c;
    const double dp = swap ? dc : da, dq = swap ? da : dc;
    const double t = dp / (dp - dq);
    Vtx m;
    m.p = add(p.p, mul(sub(q.p, p.p), t));
    m.n = normalize(add(p.n, mul(sub(q.n, p.n), t)));
    m.u = p.u + (q.u - p.u) * t;
    m.v = p.v + (q.v - p.v) * t;
    return m;
}

struct P2 {
    double x, y;
};
double area2(P2 a, P2 b, P2 c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); } // AGES-AXIS-OK: plane coordinates

// Inside or on the counter-clockwise triangle (a, b, c).
bool in_triangle(P2 p, P2 a, P2 b, P2 c)
{
    return area2(a, b, p) >= 0.0 && area2(b, c, p) >= 0.0 && area2(c, a, p) >= 0.0;
}

// Ear clipping of one polygon given as a ring of point ids (holes already bridged
// in, so an id can appear twice). `at` maps ids to plane coordinates. Emits
// counter-clockwise triangles of ids. Always terminates: when no proper ear is
// left it takes a degenerate one, then any vertex.
bool ear_clip(Host host, const Array<uint32_t>& ring, const Array<P2>& at, Array<uint32_t>* tris)
{
    const uint32_t n = ring.size();
    if (n < 3) return true;
    Array<uint32_t> next(host), prev(host);
    if (!next.resize(n) || !prev.resize(n)) return false;
    for (uint32_t i = 0; i < n; ++i) {
        next[i] = (i + 1) % n;
        prev[i] = (i + n - 1) % n;
    }
    uint32_t left = n, i = 0;
    const auto blocked = [&](uint32_t a, uint32_t b, uint32_t c) {
        const P2 pa = at[ring[a]], pb = at[ring[b]], pc = at[ring[c]];
        for (uint32_t k = next[c]; k != a; k = next[k]) {
            const uint32_t id = ring[k];
            if (id == ring[a] || id == ring[b] || id == ring[c]) continue;
            const P2 p = at[id];
            if ((p.x == pa.x && p.y == pa.y) || (p.x == pb.x && p.y == pb.y) || (p.x == pc.x && p.y == pc.y)) continue; // AGES-AXIS-OK: plane coordinates
            if (in_triangle(p, pa, pb, pc)) return true;
        }
        return false;
    };
    while (left > 3) {
        bool clipped = false;
        for (int pass = 0; pass < 3 && !clipped; ++pass) {
            uint32_t v = i;
            for (uint32_t tries = 0; tries < left; ++tries, v = next[v]) {
                const uint32_t a = prev[v], c = next[v];
                const P2 pa = at[ring[a]], pb = at[ring[v]], pc = at[ring[c]];
                const double turn = area2(pa, pb, pc);
                const double ea = (pb.x - pa.x) * (pb.x - pa.x) + (pb.y - pa.y) * (pb.y - pa.y); // AGES-AXIS-OK: plane coordinates
                const double ec = (pc.x - pb.x) * (pc.x - pb.x) + (pc.y - pb.y) * (pc.y - pb.y); // AGES-AXIS-OK: plane coordinates
                const double straight = 1e-12 * __builtin_sqrt(ea * ec);
                bool ok;
                if (pass == 0) ok = turn > straight && !blocked(a, v, c);
                else if (pass == 1) ok = turn >= -straight && !blocked(a, v, c);
                else ok = turn >= -straight;
                if (!ok) continue;
                if (!tris->push(ring[a]) || !tris->push(ring[v]) || !tris->push(ring[c])) return false;
                next[a] = c;
                prev[c] = a;
                --left;
                i = c;
                clipped = true;
                break;
            }
        }
        if (!clipped) { // nothing convex is left (a numerical knot): cut the first vertex off
            const uint32_t a = prev[i], c = next[i];
            if (!tris->push(ring[a]) || !tris->push(ring[i]) || !tris->push(ring[c])) return false;
            next[a] = c;
            prev[c] = a;
            --left;
            i = c;
        }
    }
    return tris->push(ring[prev[i]]) && tris->push(ring[i]) && tris->push(ring[next[i]]);
}

// Crossing-number test against a closed ring.
bool in_ring(P2 p, const uint32_t* ring, uint32_t n, const Array<P2>& at)
{
    bool inside = false;
    for (uint32_t i = 0, j = n - 1; i < n; j = i++) {
        const P2 a = at[ring[i]], c = at[ring[j]];
        if ((a.y > p.y) != (c.y > p.y)) { // AGES-AXIS-OK: plane coordinates
            const double x = a.x + (p.y - a.y) * (c.x - a.x) / (c.y - a.y); // AGES-AXIS-OK: plane coordinates
            if (p.x < x) inside = !inside; // AGES-AXIS-OK: plane coordinates
        }
    }
    return inside;
}

// Joins a clockwise hole into the counter-clockwise ring `outer` through a bridge
// from the hole's rightmost point to a vertex of the ring it can see.
bool bridge(Host host, Array<uint32_t>* outer, const uint32_t* hole, uint32_t hole_count, const Array<P2>& at)
{
    uint32_t m = 0;
    for (uint32_t k = 1; k < hole_count; ++k) {
        const P2 a = at[hole[k]], c = at[hole[m]];
        if (a.x > c.x || (a.x == c.x && a.y < c.y)) m = k; // AGES-AXIS-OK: plane coordinates
    }
    const P2 pm = at[hole[m]];
    const uint32_t n = outer->size();
    double best_x = 0.0;
    uint32_t edge = kNone;
    for (uint32_t i = 0; i < n; ++i) {
        const P2 a = at[(*outer)[i]], c = at[(*outer)[(i + 1) % n]];
        if ((a.y > pm.y) == (c.y > pm.y) && a.y != pm.y && c.y != pm.y) continue; // AGES-AXIS-OK: plane coordinates
        if (a.y == c.y) continue; // AGES-AXIS-OK: plane coordinates
        const double x = a.x + (pm.y - a.y) * (c.x - a.x) / (c.y - a.y); // AGES-AXIS-OK: plane coordinates
        if (x < pm.x) continue; // AGES-AXIS-OK: plane coordinates
        if ((a.y - pm.y) * (c.y - pm.y) > 0.0) continue; // AGES-AXIS-OK: plane coordinates
        if (edge == kNone || x < best_x) {
            best_x = x;
            edge = i;
        }
    }
    if (edge == kNone) return false;
    const P2 hit{best_x, pm.y}; // AGES-AXIS-OK: plane coordinates
    uint32_t pick = at[(*outer)[edge]].x > at[(*outer)[(edge + 1) % n]].x ? edge : (edge + 1) % n; // AGES-AXIS-OK: plane coordinates
    // A vertex of the ring inside (m, hit, pick) hides `pick`: take the one closest
    // in angle to the ray instead.
    const P2 pp = at[(*outer)[pick]];
    double best_tan = -1.0;
    for (uint32_t i = 0; i < n; ++i) {
        if (i == pick) continue;
        const P2 r = at[(*outer)[i]];
        if (!(r.x >= pm.x)) continue; // AGES-AXIS-OK: plane coordinates
        const bool upward = pp.y >= pm.y; // AGES-AXIS-OK: plane coordinates
        const bool inside = upward ? in_triangle(r, pm, hit, pp) : in_triangle(r, pm, pp, hit);
        if (!inside || (r.x == pm.x && r.y == pm.y)) continue; // AGES-AXIS-OK: plane coordinates
        const double dx = r.x - pm.x, dy = __builtin_fabs(r.y - pm.y); // AGES-AXIS-OK: plane coordinates
        const double t = dx > 0.0 ? dy / dx : 1e300;
        if (best_tan < 0.0 || t < best_tan) {
            best_tan = t;
            pick = i;
        }
    }
    Array<uint32_t> merged(host);
    if (!merged.append(outer->data(), pick + 1)) return false;
    for (uint32_t k = 0; k <= hole_count; ++k)
        if (!merged.push(hole[(m + k) % hole_count])) return false;
    if (!merged.push((*outer)[pick])) return false;
    if (pick + 1 < n && !merged.append(outer->data() + pick + 1, n - pick - 1)) return false;
    outer->swap(merged);
    return true;
}

// Closes the boundary left in `out` by a cut along (n, d). False on OOM only;
// a boundary that does not form loops is left open (*open set).
bool cap(const Builder& b, Piece* out, D3 n, const CutStyle& style, bool* open)
{
    Array<uint32_t> id(b.host), rep(b.host);
    if (!vertex_ids(b.host, out->verts, &id, &rep)) return false;
    Array<uint64_t> edges(b.host);
    for (const Poly& poly : out->polys)
        for (uint32_t i = 0; i < poly.count; ++i) {
            const uint32_t a = id[poly.first + i], c = id[poly.first + (i + 1) % poly.count];
            if (a != c && !edges.push((uint64_t(a) << 32) | c)) return false;
        }
    sort(edges.data(), edges.size(), [](uint64_t a, uint64_t c) { return a < c; });
    const auto count_of = [&](uint64_t key) {
        uint32_t lo = 0, hi = edges.size();
        while (lo < hi) {
            const uint32_t mid = lo + (hi - lo) / 2;
            if (edges[mid] < key) lo = mid + 1;
            else hi = mid;
        }
        uint32_t c = 0;
        while (lo + c < edges.size() && edges[lo + c] == key) ++c;
        return c;
    };
    // Each unmatched edge a->b of the kept surface becomes cap edge b->a.
    Array<uint64_t> caps(b.host);
    for (uint32_t i = 0; i < edges.size(); ++i) {
        if (i && edges[i] == edges[i - 1]) continue;
        const uint64_t e = edges[i];
        const uint32_t here = count_of(e), back = count_of((e << 32) | (e >> 32));
        for (uint32_t k = back; k < here; ++k)
            if (!caps.push((e << 32) | (e >> 32))) return false;
    }
    if (caps.empty()) return true;
    sort(caps.data(), caps.size(), [](uint64_t a, uint64_t c) { return a < c; });

    // Loops.
    Array<uint8_t> used(b.host);
    Array<uint32_t> ring_ids(b.host);
    struct Ring {
        uint32_t first, count;
        double area;
    };
    Array<Ring> rings(b.host);
    if (!used.resize(caps.size())) return false;
    const auto next_edge = [&](uint32_t from) {
        uint32_t lo = 0, hi = caps.size();
        const uint64_t key = uint64_t(from) << 32;
        while (lo < hi) {
            const uint32_t mid = lo + (hi - lo) / 2;
            if (caps[mid] < key) lo = mid + 1;
            else hi = mid;
        }
        for (; lo < caps.size() && uint32_t(caps[lo] >> 32) == from; ++lo)
            if (!used[lo]) return lo;
        return kNone;
    };
    for (uint32_t s = 0; s < caps.size(); ++s) {
        if (used[s]) continue;
        const uint32_t first = ring_ids.size();
        const uint32_t start = uint32_t(caps[s] >> 32);
        uint32_t e = s;
        bool closed = false;
        while (e != kNone) {
            used[e] = 1;
            if (!ring_ids.push(uint32_t(caps[e] >> 32))) return false;
            const uint32_t to = uint32_t(caps[e]);
            if (to == start) {
                closed = true;
                break;
            }
            e = next_edge(to);
        }
        if (!closed || ring_ids.size() - first < 3) {
            *open = *open || !closed;
            ring_ids.resize(first);
            continue;
        }
        if (!rings.push(Ring{first, ring_ids.size() - first, 0.0})) return false;
    }
    if (rings.empty()) return true;

    // Plane coordinates: counter-clockwise about n means a cross product along n.
    const D3 abs_n{__builtin_fabs(n.x), __builtin_fabs(n.y), __builtin_fabs(n.z)}; // AGES-AXIS-OK: any perpendicular
    const D3 helper = abs_n.x <= abs_n.y && abs_n.x <= abs_n.z ? D3{1, 0, 0} : abs_n.y <= abs_n.z ? D3{0, 1, 0} : D3{0, 0, 1}; // AGES-AXIS-OK: any perpendicular
    const D3 u = normalize(cross(helper, n));
    const D3 w = cross(n, u);
    Array<P2> at(b.host);
    if (!at.resize(rep.size())) return false;
    for (uint32_t k = 0; k < rep.size(); ++k) {
        const D3 p = out->verts[rep[k]].p;
        at[k] = P2{dot(p, u), dot(p, w)};
    }
    // The cap faces +n. With the source wound the other way (orientation -1), its
    // loops run clockwise: mirror them so outer loops are counter-clockwise.
    const bool flip = b.orientation < 0.0;
    for (Ring& r : rings) {
        uint32_t* ids = ring_ids.data() + r.first;
        if (flip)
            for (uint32_t i = 0, j = r.count - 1; i < j; ++i, --j) {
                const uint32_t t = ids[i];
                ids[i] = ids[j];
                ids[j] = t;
            }
        double a = 0.0;
        for (uint32_t i = 0; i < r.count; ++i) {
            const P2 p = at[ids[i]], q = at[ids[(i + 1) % r.count]];
            a += p.x * q.y - q.x * p.y; // AGES-AXIS-OK: plane coordinates
        }
        r.area = 0.5 * a;
    }

    const auto emit = [&](const uint32_t* ids, uint32_t count, bool single) {
        // single: one polygon (a convex loop); else triangles of ids.
        const auto put = [&](uint32_t k) {
            Vtx v = out->verts[rep[k]];
            v.n = n;
            v.u = dot(v.p, u) * style.uv_scale;
            v.v = dot(v.p, w) * style.uv_scale;
            return out->verts.push(v);
        };
        const uint32_t polys = single ? 1u : count / 3;
        const uint32_t per = single ? count : 3u;
        for (uint32_t t = 0; t < polys; ++t) {
            const uint32_t first = out->verts.size();
            for (uint32_t i = 0; i < per; ++i) {
                const uint32_t k = flip ? ids[t * per + (per - 1 - i)] : ids[t * per + i];
                if (!put(k)) return false;
            }
            if (!out->polys.push(Poly{first, per, style.material})) return false;
        }
        return true;
    };

    Array<uint32_t> outer(b.host), tris(b.host), owner(b.host);
    if (!owner.resize(rings.size())) return false;
    // Each hole goes to the smallest outer loop holding it.
    for (uint32_t h = 0; h < rings.size(); ++h) {
        owner[h] = kNone;
        if (rings[h].area >= 0.0) continue;
        const Ring& hole = rings[h];
        const P2 probe = at[ring_ids[hole.first]];
        double best = 0.0;
        for (uint32_t o = 0; o < rings.size(); ++o) {
            if (rings[o].area <= 0.0 || !in_ring(probe, ring_ids.data() + rings[o].first, rings[o].count, at)) continue;
            if (owner[h] == kNone || rings[o].area < best) {
                owner[h] = o;
                best = rings[o].area;
            }
        }
        if (owner[h] == kNone) *open = true; // a hole in nothing: leave it out
    }
    for (uint32_t o = 0; o < rings.size(); ++o) {
        if (rings[o].area <= 0.0) continue;
        const uint32_t* ids = ring_ids.data() + rings[o].first;
        const uint32_t count = rings[o].count;
        bool holes = false, convex = true;
        for (uint32_t h = 0; h < rings.size(); ++h)
            if (owner[h] == o) holes = true;
        for (uint32_t i = 0; i < count && convex; ++i)
            if (area2(at[ids[(i + count - 1) % count]], at[ids[i]], at[ids[(i + 1) % count]]) < 0.0) convex = false;
        if (!holes && convex) {
            if (!emit(ids, count, true)) return false;
            continue;
        }
        outer.clear();
        if (!outer.append(ids, count)) return false;
        // Holes right to left, as each bridge must see the ring as it is.
        for (;;) {
            uint32_t pick = kNone;
            double right = 0.0;
            for (uint32_t h = 0; h < rings.size(); ++h) {
                if (owner[h] != o) continue;
                double x = at[ring_ids[rings[h].first]].x; // AGES-AXIS-OK: plane coordinates
                for (uint32_t k = 1; k < rings[h].count; ++k)
                    if (at[ring_ids[rings[h].first + k]].x > x) x = at[ring_ids[rings[h].first + k]].x; // AGES-AXIS-OK: plane coordinates
                if (pick == kNone || x > right) {
                    pick = h;
                    right = x;
                }
            }
            if (pick == kNone) break;
            owner[pick] = kNone;
            if (!bridge(b.host, &outer, ring_ids.data() + rings[pick].first, rings[pick].count, at)) *open = true;
        }
        tris.clear();
        if (!ear_clip(b.host, outer, at, &tris) || !emit(tris.data(), tris.size(), false)) return false;
    }
    return true;
}

} // namespace

bool copy_piece(const Piece& from, Piece* to)
{
    to->verts.clear();
    to->polys.clear();
    return to->verts.append(from.verts.data(), from.verts.size()) && to->polys.append(from.polys.data(), from.polys.size());
}

bool clip(const Builder& b, const Piece& in, D3 n, double d, const CutStyle& style, Piece* out)
{
    const double eps = b.tolerance;
    bool outside = false, inside = false;
    for (const Vtx& v : in.verts) {
        const double dist = dot(n, v.p) - d;
        if (dist > eps) outside = true;
        else if (dist < -eps) inside = true;
    }
    if (!outside) return copy_piece(in, out);
    out->verts.clear();
    out->polys.clear();
    if (!inside) return true;

    for (const Poly& poly : in.polys) {
        bool above = false, below = false;
        for (uint32_t i = 0; i < poly.count; ++i) {
            const double dist = dot(n, in.verts[poly.first + i].p) - d;
            if (dist > eps) above = true;
            else if (dist < -eps) below = true;
        }
        const uint32_t first = out->verts.size();
        if (!above && !below) {
            // In the plane: it bounds the kept side only when it faces away from it.
            if (dot(newell(&in.verts[poly.first], poly.count), n) * b.orientation > 0.0) {
                if (!out->verts.append(&in.verts[poly.first], poly.count) || !out->polys.push(Poly{first, poly.count, poly.material}))
                    return false;
            }
            continue;
        }
        if (!above) {
            if (!out->verts.append(&in.verts[poly.first], poly.count) || !out->polys.push(Poly{first, poly.count, poly.material}))
                return false;
            continue;
        }
        if (!below) continue;
        for (uint32_t i = 0; i < poly.count; ++i) {
            const Vtx& a = in.verts[poly.first + i];
            const Vtx& c = in.verts[poly.first + (i + 1) % poly.count];
            const double da = dot(n, a.p) - d, dc = dot(n, c.p) - d;
            if (da <= eps && !out->verts.push(a)) return false;
            if ((da < -eps && dc > eps) || (da > eps && dc < -eps))
                if (!out->verts.push(crossing(a, da, c, dc))) return false;
        }
        const uint32_t count = out->verts.size() - first;
        bool flat = true;
        for (uint32_t i = first; i < out->verts.size(); ++i)
            if (__builtin_fabs(dot(n, out->verts[i].p) - d) > eps) flat = false;
        if (count < 3 || flat) out->verts.resize(first);
        else if (!out->polys.push(Poly{first, count, poly.material})) return false;
    }
    bool open = false;
    if (!cap(b, out, n, style, &open)) return false;
    if (open) ++b.open_caps;
    return true;
}

bool convex(const Builder& b, const Piece& p)
{
    if (p.verts.empty()) return true;
    D3 lo = p.verts[0].p, hi = lo;
    for (const Vtx& v : p.verts) {
        lo = {v.p.x < lo.x ? v.p.x : lo.x, v.p.y < lo.y ? v.p.y : lo.y, v.p.z < lo.z ? v.p.z : lo.z}; // AGES-AXIS-OK: bounds
        hi = {v.p.x > hi.x ? v.p.x : hi.x, v.p.y > hi.y ? v.p.y : hi.y, v.p.z > hi.z ? v.p.z : hi.z}; // AGES-AXIS-OK: bounds
    }
    const double diagonal = length(sub(hi, lo));
    const double tolerance = 1e-4 * diagonal;
    for (const Poly& poly : p.polys) {
        D3 face = newell(&p.verts[poly.first], poly.count);
        if (!(length(face) > 1e-12 * diagonal * diagonal)) continue;
        face = mul(normalize(face), b.orientation);
        const D3 a = p.verts[poly.first].p;
        for (const Vtx& v : p.verts)
            if (dot(face, sub(v.p, a)) > tolerance) return false;
    }
    return true;
}

ages_result islands(const Builder& b, const Piece& p, Array<uint32_t>* group, uint32_t* out_count)
{
    *out_count = 0;
    const uint32_t polys = p.polys.size();
    if (!group->resize(polys)) return AGES_ERR_OUT_OF_MEMORY;
    if (!polys) return AGES_OK;
    Array<uint32_t> id(b.host), rep(b.host), parent(b.host);
    if (!vertex_ids(b.host, p.verts, &id, &rep) || !parent.resize(polys)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < polys; ++i) parent[i] = i;
    const auto root = [&](uint32_t i) {
        while (parent[i] != i) {
            parent[i] = parent[parent[i]];
            i = parent[i];
        }
        return i;
    };
    // Polygons sharing an edge (either direction) are one surface.
    struct EdgeRef {
        uint64_t key;
        uint32_t poly;
    };
    Array<EdgeRef> refs(b.host);
    for (uint32_t k = 0; k < polys; ++k) {
        const Poly& poly = p.polys[k];
        for (uint32_t i = 0; i < poly.count; ++i) {
            uint32_t a = id[poly.first + i], c = id[poly.first + (i + 1) % poly.count];
            if (a == c) continue;
            if (a > c) {
                const uint32_t t = a;
                a = c;
                c = t;
            }
            if (!refs.push(EdgeRef{(uint64_t(a) << 32) | c, k})) return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    sort(refs.data(), refs.size(), [](const EdgeRef& x, const EdgeRef& y) {
        return x.key < y.key || (x.key == y.key && x.poly < y.poly);
    });
    for (uint32_t i = 1; i < refs.size(); ++i) {
        if (refs[i].key != refs[i - 1].key) continue;
        const uint32_t ra = root(refs[i].poly), rc = root(refs[i - 1].poly);
        if (ra < rc) parent[rc] = ra;
        else if (rc < ra) parent[ra] = rc;
    }
    // Surfaces in order of their first polygon, with signed volumes.
    Array<uint32_t> surface(b.host);
    struct Surface {
        double volume;
        D3 lo, hi;
        uint32_t solid;              // the solid it belongs to (itself for an outward shell)
    };
    Array<Surface> surfaces(b.host);
    if (!surface.resize(polys)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t k = 0; k < polys; ++k) {
        const uint32_t r = root(k);
        if (r == k) {
            surface[k] = surfaces.size();
            if (!surfaces.push(Surface{0.0, p.verts[p.polys[k].first].p, p.verts[p.polys[k].first].p, kNone}))
                return AGES_ERR_OUT_OF_MEMORY;
        }
        const uint32_t s = surface[r];
        surface[k] = s;
        const Poly& poly = p.polys[k];
        surfaces[s].volume += moments(b, p.verts.data(), &poly, 1).volume;
        for (uint32_t i = 0; i < poly.count; ++i) {
            const D3 v = p.verts[poly.first + i].p;
            Surface& f = surfaces[s];
            f.lo = {v.x < f.lo.x ? v.x : f.lo.x, v.y < f.lo.y ? v.y : f.lo.y, v.z < f.lo.z ? v.z : f.lo.z}; // AGES-AXIS-OK: bounds
            f.hi = {v.x > f.hi.x ? v.x : f.hi.x, v.y > f.hi.y ? v.y : f.hi.y, v.z > f.hi.z ? v.z : f.hi.z}; // AGES-AXIS-OK: bounds
        }
    }
    // Ray parity against one surface, along a direction no mesh axis lines up with.
    const D3 ray = normalize(D3{0.5773, 0.6123, 0.5407});
    const auto inside = [&](D3 q, uint32_t s) {
        uint32_t hits = 0;
        for (uint32_t k = 0; k < polys; ++k) {
            if (surface[k] != s) continue;
            const Poly& poly = p.polys[k];
            const D3 a = p.verts[poly.first].p;
            for (uint32_t i = 1; i + 1 < poly.count; ++i) {
                const D3 e1 = sub(p.verts[poly.first + i].p, a), e2 = sub(p.verts[poly.first + i + 1].p, a);
                const D3 h = cross(ray, e2);
                const double det = dot(e1, h);
                if (__builtin_fabs(det) < 1e-300) continue;
                const double f = 1.0 / det;
                const D3 sv = sub(q, a);
                const double bu = f * dot(sv, h);
                if (bu < 0.0 || bu > 1.0) continue;
                const D3 qv = cross(sv, e1);
                const double bv = f * dot(ray, qv);
                if (bv < 0.0 || bu + bv > 1.0) continue;
                if (f * dot(e2, qv) > 0.0) ++hits;
            }
        }
        return (hits & 1u) != 0;
    };
    double whole = 0.0;
    for (const Surface& s : surfaces)
        if (s.volume > 0.0) whole += s.volume;
    const double tiny = 1e-9 * whole;
    uint32_t solids = 0;
    Array<uint32_t> solid_index(b.host);
    if (!solid_index.resize(surfaces.size())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t s = 0; s < surfaces.size(); ++s) {
        solid_index[s] = kNone;
        if (surfaces[s].volume > tiny) solid_index[s] = solids++;
    }
    for (uint32_t s = 0; s < surfaces.size(); ++s) {
        if (surfaces[s].volume > tiny) {
            surfaces[s].solid = solid_index[s];
            continue;
        }
        if (surfaces[s].volume > -tiny) continue; // a sliver with no volume: dropped
        // A cavity: the smallest solid around it.
        const D3 probe = p.verts[p.polys[0].first].p;
        D3 q = probe;
        for (uint32_t k = 0; k < polys; ++k)
            if (surface[k] == s) {
                q = p.verts[p.polys[k].first].p;
                break;
            }
        double best = 0.0;
        for (uint32_t o = 0; o < surfaces.size(); ++o) {
            const Surface& f = surfaces[o];
            if (!(f.volume > tiny)) continue;
            const Surface& c = surfaces[s];
            if (c.lo.x < f.lo.x || c.lo.y < f.lo.y || c.lo.z < f.lo.z || c.hi.x > f.hi.x || c.hi.y > f.hi.y || // AGES-AXIS-OK: bounds
                c.hi.z > f.hi.z) // AGES-AXIS-OK: bounds
                continue;
            if (!inside(q, o)) continue;
            if (surfaces[s].solid == kNone || f.volume < best) {
                surfaces[s].solid = solid_index[o];
                best = f.volume;
            }
        }
    }
    for (uint32_t k = 0; k < polys; ++k) (*group)[k] = surfaces[surface[k]].solid;
    *out_count = solids;
    return AGES_OK;
}

} // namespace ages::destruct::build
