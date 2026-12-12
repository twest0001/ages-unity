// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/GJK.h
//           (GJKPenetrationImpl, GJKDistance, GJKRaycast, GJKRaycast2)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: GJK runs on the shape cores (exact for the polytope, segment and point
// cores we have) and margins are added afterwards; the raycast advances by the
// exact core separation along the closest normal, so it needs no distance
// tolerance of its own.

#include "gjk.hpp"

#include "systems/phys/common/dmath64.hpp"
#include "simplex.hpp"

namespace ages {
namespace phys {
namespace core {
namespace {

constexpr int32_t kMaxGjkIterations = 64;
constexpr Real kTouch2 = Real(1e-18);       // squared core distance treated as overlap (cm^2)
constexpr Real kRelative = Real(1e-12);     // relative progress that ends the loop
constexpr Real kCastTolerance = Real(1e-7); // cm

void add_vertex(Simplex& s, const SupportShape& a, const SupportShape& b, const RelativeXf& xf, const Vec3& v,
                int32_t& va, int32_t& vb)
{
    const Vec3 sa = a.support_core(-v, va);
    const Vec3 sb = xf.point(b.support_core(xf.q.unrotate_vector(v), vb));
    s.a[s.num] = sa;
    s.b[s.num] = sb;
    s.w[s.num] = sa - sb;
}

// Core distance. Returns false when the cores overlap (simplex is then the seed for EPA).
bool core_distance(const SupportShape& a, const SupportShape& b, const RelativeXf& xf, Simplex& s, Vec3& out_v,
                   int32_t& va, int32_t& vb)
{
    Vec3 v = a.center() - xf.point(b.center());
    if (v.size_squared() < Real(1e-12)) v = Vec3(1, 0, 0);  // AGES-AXIS-OK: arbitrary start direction
    if (s.num == 0) {
        add_vertex(s, a, b, xf, v, va, vb);
        s.num = 1;
        s.bary[0] = 1;
        v = s.w[0];
    } else {
        v = simplex_closest_to_origin(s);
        if (s.num == 4) return false;
    }

    Real best2 = v.size_squared();
    for (int32_t it = 0; it < kMaxGjkIterations; ++it) {
        if (best2 <= kTouch2) return false;
        add_vertex(s, a, b, xf, v, va, vb);
        const Vec3 w = s.w[s.num];
        // No support point lies closer to the origin than v: converged.
        if (best2 - Vec3::dot(v, w) <= kRelative * best2) break;
        bool repeated = false;
        for (int32_t i = 0; i < s.num; ++i) repeated = repeated || (s.w[i] - w).size_squared() <= kTouch2;
        if (repeated) break;
        Simplex previous = s;
        s.num += 1;
        const Vec3 next = simplex_closest_to_origin(s);
        if (s.num == 4) return false;
        const Real next2 = next.size_squared();
        if (!(next2 < best2)) {   // degenerate: keep the previous answer
            s = previous;
            break;
        }
        v = next;
        best2 = next2;
    }
    out_v = v;
    return true;
}

void witness(const Simplex& s, Vec3& a, Vec3& b)
{
    a = Vec3();
    b = Vec3();
    for (int32_t i = 0; i < s.num; ++i) {
        a += s.a[i] * s.bary[i];
        b += s.b[i] * s.bary[i];
    }
}

void load_warm(const GjkWarmStart& warm, const RelativeXf& xf, Simplex& s)
{
    const int32_t n = warm.num_verts;
    if (n < 1 || n > 3) return;
    for (int32_t i = 0; i < n; ++i) {
        s.a[i] = warm.as[i];
        s.b[i] = xf.point(warm.bs[i]);
        s.w[i] = s.a[i] - s.b[i];
    }
    s.num = n;
}

void store_warm(const Simplex& s, const RelativeXf& xf, GjkWarmStart& warm)
{
    const int32_t n = s.num < 4 ? s.num : 3;
    for (int32_t i = 0; i < 4; ++i) {
        warm.as[i] = i < n ? s.a[i] : Vec3();
        warm.bs[i] = i < n ? xf.inverse_point(s.b[i]) : Vec3();
        warm.barycentric[i] = i < n ? s.bary[i] : Real(0);
    }
    warm.num_verts = n;
    warm._pad0 = 0;
}

// A separating direction for touching or crossing cores whose configuration
// difference is flat (points, segments, a triangle), where EPA has no volume.
Vec3 degenerate_normal(const SupportShape& a, const SupportShape& b, const RelativeXf& xf)
{
    const Vec3 delta = xf.point(b.center()) - a.center();
    if (a.kind == SupportKind::Triangle) {
        const Vec3 n = Vec3::cross(a.p1 - a.p0, a.p2 - a.p0).get_safe_normal(0);
        return Vec3::dot(n, delta) < 0 ? -n : n;
    }
    const bool seg_a = a.kind == SupportKind::Segment, seg_b = b.kind == SupportKind::Segment;
    const Vec3 da = seg_a ? (a.p1 - a.p0).get_safe_normal(0) : Vec3();
    const Vec3 db = seg_b ? xf.q.rotate_vector(b.p1 - b.p0).get_safe_normal(0) : Vec3();
    if (seg_a && seg_b) {
        const Vec3 n = Vec3::cross(da, db);
        if (n.size_squared() > Real(1e-12)) {
            const Vec3 unit = n.get_safe_normal(0);
            return Vec3::dot(unit, delta) < 0 ? -unit : unit;
        }
    }
    const Vec3 axis = seg_a ? da : db;
    if (axis.size_squared() > 0) {
        const Vec3 across = delta - axis * Vec3::dot(delta, axis);
        if (across.size_squared() > Real(1e-12)) return across.get_safe_normal(0);
        return axis.get_orthogonal_vector().get_safe_normal(0);
    }
    // AGES-AXIS-OK: arbitrary fallback direction
    return delta.size_squared() > kTouch2 ? delta.get_safe_normal(0) : Vec3(1, 0, 0);
}

}  // namespace

void gjk_penetration(const SupportShape& a, const SupportShape& b, const RelativeXf& xf, Real thickness,
                     GjkResult& out, GjkWarmStart* warm)
{
    Simplex s;
    // A warm simplex is only a starting set; it must not change the answer, so it is
    // used for separated pairs only (an enclosing seed would confuse EPA).
    if (warm) load_warm(*warm, xf, s);
    out.vertex_a = out.vertex_b = 0;
    Vec3 v;
    const Real margin_a = a.margin + thickness;
    const Real margin_b = b.margin;
    bool separated = core_distance(a, b, xf, s, v, out.vertex_a, out.vertex_b);
    if (separated) {
        const Real dist = v.size();
        Vec3 pa, pb;
        witness(s, pa, pb);
        out.normal = -v / dist;
        out.phi = dist - margin_a - margin_b;
        out.point_a = pa + out.normal * margin_a;
        out.point_b = pb - out.normal * margin_b;
        if (warm) store_warm(s, xf, *warm);
        return;
    }

    Real depth = 0;
    Vec3 n, pa, pb;
    if (!epa(a, b, xf, s, depth, n, pa, pb)) {
        depth = 0;
        n = degenerate_normal(a, b, xf);
        witness(s, pa, pb);
    }
    out.normal = n;
    out.phi = -depth - margin_a - margin_b;
    out.point_a = pa + n * margin_a;
    out.point_b = pb - n * margin_b;
    if (warm) warm->num_verts = 0;
}

bool gjk_cast(const SupportShape& a, const SupportShape& b, const RelativeXf& xf, const Vec3& dir, Real length,
              Real thickness, bool compute_mtd, GjkCastHit& out)
{
    const Real margin_a = a.margin + thickness;
    const Real margin = margin_a + b.margin;
    RelativeXf moved = xf;
    Real t = 0;
    Vec3 normal = -dir;
    Vec3 position;
    for (int32_t it = 0; it < kMaxGjkIterations; ++it) {
        Simplex s;
        Vec3 v;
        int32_t va = 0, vb = 0;
        moved.t = xf.t + dir * t;
        const bool separated = core_distance(a, b, moved, s, v, va, vb);
        const Real dist = separated ? v.size() : Real(0);
        const Real sep = dist - margin;
        if (!separated || sep <= kCastTolerance) {
            // Zero-margin cores that overlap have sep == -0.
            if (it == 0 && (!separated || sep < 0)) {
                out.initial_overlap = true;
                out.time = 0;
                out.normal = -dir;
                out.position = moved.t;
                if (compute_mtd) {
                    GjkResult r;
                    gjk_penetration(a, b, xf, thickness, r);
                    out.time = r.phi;
                    out.normal = r.normal;
                    out.position = r.point_a;
                }
                return true;
            }
            if (separated && dist > 0) {
                Vec3 pa, pb;
                witness(s, pa, pb);
                normal = -v / dist;
                position = pa + normal * margin_a;
            }
            out.initial_overlap = it == 0;
            out.time = t;
            out.normal = normal;
            out.position = position;
            return true;
        }
        normal = -v / dist;
        {
            Vec3 pa, pb;
            witness(s, pa, pb);
            position = pa + normal * margin_a;
        }
        const Real closing = -Vec3::dot(dir, normal);
        if (!(closing > Real(1e-12))) return false;
        t += sep / closing;
        if (t > length) return false;
    }
    // Slow (grazing) convergence: accept only if the surfaces are practically touching.
    Simplex s;
    Vec3 v;
    int32_t va = 0, vb = 0;
    moved.t = xf.t + dir * t;
    if (core_distance(a, b, moved, s, v, va, vb) && v.size() - margin > Real(1e-3)) return false;
    out.initial_overlap = false;
    out.time = t;
    out.normal = normal;
    out.position = position;
    return true;
}

}  // namespace core
}  // namespace phys
}  // namespace ages
