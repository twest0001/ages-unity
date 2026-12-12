// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/EPA.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: fixed stack storage instead of growable arrays, a linear scan for the
// closest face instead of re-sorting the queue, and a tight tolerance (the cores
// are polytopes, so EPA terminates exactly).

#include <float.h>

#include "systems/phys/common/dmath64.hpp"
#include "gjk.hpp"
#include "simplex.hpp"

namespace ages {
namespace phys {
namespace core {
namespace {

constexpr int32_t kMaxVerts = 4 + 128 + 4;
constexpr int32_t kMaxEntries = 512;
constexpr int32_t kMaxIterations = 128;

struct Entry {
    Vec3 normal;
    Real distance;
    int32_t idx[3];
    int16_t adj_face[3];
    int8_t adj_edge[3];
    bool obsolete;
    bool queued;
};

struct Flood {
    int16_t entry;
    int8_t edge;
};

struct Polytope {
    const SupportShape* a;
    const SupportShape* b;
    const RelativeXf* xf;
    int32_t num_verts;
    int32_t num_entries;
    Vec3 va[kMaxVerts];
    Vec3 vb[kMaxVerts];
    Entry entries[kMaxEntries];

    Vec3 w(int32_t i) const { return va[i] - vb[i]; }

    void support(const Vec3& dir, Vec3& sa, Vec3& sb) const
    {
        int32_t id = 0;
        sa = a->support_core(dir, id);
        sb = xf->point(b->support_core(xf->q.unrotate_vector(-dir), id));
    }
    void push(const Vec3& sa, const Vec3& sb)
    {
        va[num_verts] = sa;
        vb[num_verts] = sb;
        ++num_verts;
    }
    void add_farther_point(const Vec3& dir)
    {
        Vec3 a0, b0, a1, b1;
        support(dir, a0, b0);
        support(-dir, a1, b1);
        if (Vec3::dot(a1 - b1, -dir) >= Vec3::dot(a0 - b0, dir)) push(a1, b1);
        else push(a0, b0);
    }
    // TEPAEntry::Initialize
    bool init_entry(int32_t e, int32_t i0, int32_t i1, int32_t i2, int32_t f0, int32_t f1, int32_t f2, int32_t g0,
                    int32_t g1, int32_t g2)
    {
        const Vec3 v0 = w(i0);
        const Vec3 n = Vec3::cross(w(i1) - v0, w(i2) - v0);
        const Real len2 = n.size_squared();
        if (!(len2 >= Real(1e-24))) return false;
        Entry& out = entries[e];
        out.normal = n * (1 / dm::sqrt(len2));
        out.idx[0] = i0;
        out.idx[1] = i1;
        out.idx[2] = i2;
        out.adj_face[0] = int16_t(f0);
        out.adj_face[1] = int16_t(f1);
        out.adj_face[2] = int16_t(f2);
        out.adj_edge[0] = int8_t(g0);
        out.adj_edge[1] = int8_t(g1);
        out.adj_edge[2] = int8_t(g2);
        out.distance = Vec3::dot(out.normal, v0);
        out.obsolete = false;
        out.queued = false;
        return true;
    }
    void swap_winding(Entry& e)
    {
        const int32_t t = e.idx[0];
        e.idx[0] = e.idx[1];
        e.idx[1] = t;
        entries[e.adj_face[1]].adj_edge[e.adj_edge[1]] = 2;
        entries[e.adj_face[2]].adj_edge[e.adj_edge[2]] = 1;
        const int16_t f = e.adj_face[1];
        e.adj_face[1] = e.adj_face[2];
        e.adj_face[2] = f;
        const int8_t g = e.adj_edge[1];
        e.adj_edge[1] = e.adj_edge[2];
        e.adj_edge[2] = g;
        e.normal = -e.normal;
        e.distance = -e.distance;
    }
    bool origin_projects_inside(const Entry& e) const
    {
        const Vec3 p = e.normal * e.distance;
        const Vec3 pa = w(e.idx[0]) - p, pb = w(e.idx[1]) - p, pc = w(e.idx[2]) - p;
        const Real s0 = Vec3::dot(Vec3::cross(pa, pc), e.normal);
        const Real s1 = Vec3::dot(Vec3::cross(pc, pb), e.normal);
        if ((s0 < 0 && s1 > 0) || (s0 > 0 && s1 < 0)) return false;
        const Real s2 = Vec3::dot(Vec3::cross(pb, pa), e.normal);
        if ((s0 < 0 && s2 > 0) || (s0 > 0 && s2 < 0)) return false;
        return true;
    }
    bool init_tetrahedron()
    {
        bool ok = init_entry(0, 1, 2, 3, 3, 1, 2, 1, 1, 1);
        ok = init_entry(1, 0, 3, 2, 2, 0, 3, 2, 1, 0) && ok;
        ok = init_entry(2, 0, 1, 3, 3, 0, 1, 2, 2, 0) && ok;
        ok = init_entry(3, 0, 2, 1, 1, 0, 2, 2, 0, 0) && ok;
        return ok;
    }
    // InitializeEPA
    bool initialize()
    {
        num_entries = 4;
        bool ok = false;
        if (num_verts == 1) add_farther_point(Vec3(0, 0, 1));  // AGES-AXIS-OK: arbitrary search direction
        if (num_verts == 2) {
            const Vec3 dir = w(1) - w(0);
            if (!(dir.size_squared() > Real(1e-12))) return false;
            int32_t axis = 0;
            Real min_val = DBL_MAX;
            for (int32_t i = 0; i < 3; ++i) {
                if (min_val > dm::abs(dir[i])) {
                    min_val = dm::abs(dir[i]);
                    axis = i;
                }
            }
            Vec3 other;
            other[axis] = 1;
            const Vec3 o1 = Vec3::cross(dir, other);
            const Vec3 o2 = Vec3::cross(o1, dir);
            add_farther_point(o1);
            add_farther_point(o2);
            ok = init_tetrahedron();
        } else if (num_verts == 3) {
            const Vec3 n = Vec3::cross(w(2) - w(0), w(1) - w(0));
            if (!(n.size_squared() > Real(1e-24))) return false;
            add_farther_point(n.get_safe_normal(0));
            ok = init_tetrahedron();
        } else if (num_verts == 4) {
            ok = init_tetrahedron();
        }
        if (!ok) return false;
        Real max_signed = 0;
        for (int32_t i = 0; i < 4; ++i) {
            if (dm::abs(entries[i].distance) > dm::abs(max_signed)) max_signed = entries[i].distance;
        }
        if (max_signed < 0) {
            for (int32_t i = 0; i < 4; ++i) swap_winding(entries[i]);
        }
        return true;
    }
};

}  // namespace

bool epa(const SupportShape& a, const SupportShape& b, const RelativeXf& xf, const Simplex& seed, Real& out_depth,
         Vec3& out_normal, Vec3& out_a, Vec3& out_b)
{
    Polytope p;
    p.a = &a;
    p.b = &b;
    p.xf = &xf;
    p.num_verts = 0;
    for (int32_t i = 0; i < seed.num; ++i) p.push(seed.a[i], seed.b[i]);
    if (!p.initialize()) return false;

    for (int32_t i = 0; i < 4; ++i) {
        p.entries[i].queued = p.entries[i].distance <= 0 || p.origin_projects_inside(p.entries[i]);
    }

    Entry last = p.entries[0];
    for (int32_t i = 1; i < 4; ++i) {
        if (p.entries[i].distance < last.distance) last = p.entries[i];
    }
    Real upper = DBL_MAX;
    // A face lying on the plane that set `upper` can compute a distance a few ulps above
    // it, and it is the answer: compare with a rounding allowance.
    Real limit = DBL_MAX;
    Flood border[kMaxEntries / 4];
    Flood stack[kMaxEntries / 2];
    for (int32_t iteration = 0; iteration < kMaxIterations; ++iteration) {
        int32_t best = kIndexNone;
        for (int32_t i = 0; i < p.num_entries; ++i) {
            const Entry& e = p.entries[i];
            if (e.queued && !e.obsolete && (best == kIndexNone || e.distance < p.entries[best].distance)) best = i;
        }
        if (best == kIndexNone) break;
        Entry& entry = p.entries[best];
        entry.queued = false;
        if (entry.distance > limit) break;

        Vec3 sa, sb;
        p.support(entry.normal, sa, sb);
        const Vec3 w = sa - sb;
        const Real support_distance = Vec3::dot(entry.normal, w);
        if (support_distance < upper) {
            upper = support_distance;
            limit = upper + Real(1e-9) * (1 + dm::abs(upper));
        }
        last = entry;
        // The face is on the boundary of the difference: done.
        if (upper <= entry.distance + Real(1e-10) * (1 + dm::abs(entry.distance))) break;
        if (p.num_verts >= kMaxVerts) break;
        const int32_t new_vert = p.num_verts;
        p.push(sa, sb);
        entry.obsolete = true;

        // EPAComputeVisibilityBorder: flood the faces visible from w.
        int32_t num_border = 0, num_stack = 0;
        bool overflow = false;
        for (int32_t i = 0; i < 3; ++i) stack[num_stack++] = Flood{entry.adj_face[i], entry.adj_edge[i]};
        while (num_stack > 0) {
            const Flood f = stack[--num_stack];
            Entry& e = p.entries[f.entry];
            if (e.obsolete) continue;
            if (Vec3::dot(e.normal, w) - e.distance <= Real(1e-8)) {
                if (num_border >= kMaxEntries / 4) { overflow = true; break; }
                border[num_border++] = f;
            } else {
                e.obsolete = true;
                const int32_t i1 = (f.edge + 1) % 3, i2 = (f.edge + 2) % 3;
                if (num_stack + 2 > kMaxEntries / 2) { overflow = true; break; }
                stack[num_stack++] = Flood{e.adj_face[i1], e.adj_edge[i1]};
                stack[num_stack++] = Flood{e.adj_face[i2], e.adj_edge[i2]};
            }
        }
        if (overflow || num_border < 3 || p.num_entries + num_border > kMaxEntries) break;

        const int32_t first = p.num_entries;
        p.num_entries += num_border;
        bool degenerate = false;
        for (int32_t k = 0; k < num_border; ++k) {
            const int32_t index = first + k;
            const int32_t border_entry = border[k].entry;
            const int32_t edge0 = border[k].edge;
            const int32_t edge1 = (edge0 + 1) % 3;
            const int32_t next = (k + 1) < num_border ? index + 1 : first;
            const int32_t prev = index > first ? index - 1 : first + num_border - 1;
            Entry& be = p.entries[border_entry];
            const bool valid = p.init_entry(index, be.idx[edge1], be.idx[edge0], new_vert, border_entry, prev, next,
                                            edge0, 2, 1);
            be.adj_face[edge0] = int16_t(index);
            be.adj_edge[edge0] = 0;
            if (!valid) {
                degenerate = true;
                break;
            }
            Entry& ne = p.entries[index];
            if (ne.distance <= limit) ne.queued = ne.distance <= 0 || p.origin_projects_inside(ne);
        }
        if (degenerate) break;
    }

    // ComputeEPAResults
    Simplex s;
    s.num = 3;
    for (int32_t i = 0; i < 3; ++i) {
        s.a[i] = p.va[last.idx[i]];
        s.b[i] = p.vb[last.idx[i]];
        s.w[i] = s.a[i] - s.b[i];
    }
    Vec3 dir = simplex_closest_to_origin(s);
    Real depth = dir.size();
    if (depth < Real(1e-8)) {
        dir = last.normal;
        if (last.distance < 0) depth = -depth;
    } else {
        dir = dir / depth;
        if (last.distance < 0) {
            dir = -dir;
            depth = -depth;
        }
    }
    out_depth = depth;
    out_normal = dir;
    out_a = Vec3();
    out_b = Vec3();
    for (int32_t i = 0; i < s.num; ++i) {
        out_a += s.a[i] * s.bary[i];
        out_b += s.b[i] * s.bary[i];
    }
    return true;
}

}  // namespace core
}  // namespace phys
}  // namespace ages
