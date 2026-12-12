// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/GJKShape.h, Sphere.h, Capsule.h, Box.h,
//           Convex.h (GetMarginAdjustedVertexScaled), Triangle.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "support.hpp"

#include "systems/phys/common/dmath64.hpp"

namespace ages {
namespace phys {
namespace core {

Vec3 SupportShape::convex_vertex(uint32_t i) const
{
    const ConvexData& c = *convex;
    const Vec3 v = Vec3(c.vertices()[i]) * scale;
    if (!(margin > 0)) return v;

    // Move the three planes meeting at the vertex inwards by the margin, in scaled
    // space, and intersect them (the shrunk hull's corner).
    const uint8_t* vp = c.vertex_planes() + 3 * i;
    Vec3 n[3];
    Real d[3];
    for (int32_t k = 0; k < 3; ++k) {
        const ConvexPlane& p = c.planes()[vp[k]];
        const Vec3 pn(p.n);
        n[k] = Vec3(pn.x / scale.x, pn.y / scale.y, pn.z / scale.z).get_safe_normal();
        d[k] = Vec3::dot(n[k], v) - margin;
    }
    const Vec3 c12 = Vec3::cross(n[1], n[2]);
    const Real det = Vec3::dot(n[0], c12);
    if (dm::abs(det) < Real(1e-6)) {
        return v - (n[0] + n[1] + n[2]).get_safe_normal() * margin;
    }
    return (c12 * d[0] + Vec3::cross(n[2], n[0]) * d[1] + Vec3::cross(n[0], n[1]) * d[2]) / det;
}

Vec3 SupportShape::support_core(const Vec3& dir, int32_t& vertex) const
{
    switch (kind) {
    case SupportKind::Point:
        vertex = 0;
        return p0;
    case SupportKind::Segment: {
        const bool first = Vec3::dot(dir, p0) >= Vec3::dot(dir, p1);
        vertex = first ? 0 : 1;
        return first ? p0 : p1;
    }
    case SupportKind::Box:
        vertex = (dir.x >= 0 ? 1 : 0) | (dir.y >= 0 ? 2 : 0) | (dir.z >= 0 ? 4 : 0);
        return Vec3(dir.x >= 0 ? p1.x : p0.x, dir.y >= 0 ? p1.y : p0.y, dir.z >= 0 ? p1.z : p0.z);
    case SupportKind::Triangle: {
        const Real a = Vec3::dot(dir, p0), b = Vec3::dot(dir, p1), c = Vec3::dot(dir, p2);
        if (a >= b && a >= c) { vertex = 0; return p0; }
        if (b >= c) { vertex = 1; return p1; }
        vertex = 2;
        return p2;
    }
    case SupportKind::Convex: {
        const ConvexData& c = *convex;
        const Vec3 local = dir * scale;   // dot(dir, S v) == dot(S dir, v)
        const Vec3f* verts = c.vertices();
        uint32_t best = 0;
        Real best_dot = Vec3::dot(local, Vec3(verts[0]));
        for (uint32_t i = 1; i < c.vertex_count; ++i) {
            const Real d = Vec3::dot(local, Vec3(verts[i]));
            if (d > best_dot) {
                best_dot = d;
                best = i;
            }
        }
        vertex = int32_t(best);
        return convex_vertex(best);
    }
    }
    vertex = 0;
    return p0;
}

Vec3 SupportShape::support(const Vec3& dir, Real thickness, int32_t& vertex) const
{
    Vec3 s = support_core(dir, vertex);
    const Real r = margin + thickness;
    if (r != 0) s += dir.get_safe_normal() * r;
    return s;
}

Vec3 SupportShape::center() const
{
    switch (kind) {
    case SupportKind::Point: return p0;
    case SupportKind::Segment:
    case SupportKind::Box: return (p0 + p1) * Real(0.5);
    case SupportKind::Triangle: return (p0 + p1 + p2) / Real(3);
    case SupportKind::Convex: return convex->center_of_mass * scale;
    }
    return p0;
}

bool make_support_shape(const GeomRef& g, SupportShape& out)
{
    out = SupportShape();
    switch (g.type) {
    case GeomType::Sphere:
        out.kind = SupportKind::Point;
        out.p0 = g.p0;
        out.margin = g.radius;
        return true;
    case GeomType::Capsule:
        out.kind = SupportKind::Segment;
        out.p0 = g.p0;
        out.p1 = g.p1;
        out.margin = g.radius;
        return true;
    case GeomType::Box:
        out.kind = SupportKind::Box;
        out.p0 = g.p0;
        out.p1 = g.p1;
        out.margin = g.margin;
        return true;
    case GeomType::Convex:
        if (!g.data) return false;
        out.kind = SupportKind::Convex;
        out.convex = g.convex();
        out.scale = (g.flags & kGeomFlagScaled) ? g.scale : Vec3(1, 1, 1);
        out.margin = g.margin;
        return true;
    case GeomType::TriangleMesh:
    case GeomType::HeightField:
        return false;
    }
    return false;
}

SupportShape make_triangle_shape(const Vec3& a, const Vec3& b, const Vec3& c)
{
    SupportShape s;
    s.kind = SupportKind::Triangle;
    s.p0 = a;
    s.p1 = b;
    s.p2 = c;
    return s;
}

}  // namespace core
}  // namespace phys
}  // namespace ages
