// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/GeometryQueries.h, Convex.h (RaycastImp),
//           TriangleMeshImplicitObject.h, HeightField.h (raycast, overlap and sweep entry points)
//           Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/GeometryQueries.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: the per-type virtuals and the OverlapQuery / SweepQuery dispatch as
// switches. MTD normals point from g towards b (move b along it to separate).

#include <float.h>

#include "../convex/convex_data.hpp"
#include "../gjk/gjk.hpp"
#include "systems/phys/common/dmath64.hpp"
#include "../mesh/triangle_source.hpp"
#include "primitives.hpp"

namespace ages {
namespace phys {
namespace {

using core::GjkCastHit;
using core::GjkResult;
using core::RelativeXf;
using core::SupportKind;
using core::SupportShape;
using core::Triangle;
using core::TriangleSource;

RelativeXf relative(const RigidTransform3& a, const RigidTransform3& b)
{
    RelativeXf xf;
    xf.q = a.rotation.inverse() * b.rotation;
    xf.t = a.rotation.unrotate_vector(b.translation - a.translation);
    return xf;
}

Vec3 scale_of(const GeomRef& g) { return (g.flags & kGeomFlagScaled) ? g.scale : Vec3(1, 1, 1); }

// The scaled plane of a convex face.
void convex_plane(const ConvexData& c, const Vec3& scale, uint32_t face, Vec3& n, Real& d)
{
    const ConvexPlane& p = c.planes()[face];
    const Vec3 pn(p.n);
    const Vec3 on = pn * Real(p.d) * scale;
    n = Vec3(pn.x / scale.x, pn.y / scale.y, pn.z / scale.z).get_safe_normal(0);
    d = Vec3::dot(n, on);
}

int32_t convex_face_for_normal(const ConvexData& c, const Vec3& scale, const Vec3& normal)
{
    int32_t best = kIndexNone;
    Real best_dot = -DBL_MAX;
    for (uint32_t f = 0; f < c.face_count; ++f) {
        Vec3 n;
        Real d;
        convex_plane(c, scale, f, n, d);
        const Real dot = Vec3::dot(n, normal);
        if (dot > best_dot) {
            best_dot = dot;
            best = int32_t(f);
        }
    }
    return best;
}

// Ray against a margin-free convex hull (FConvex::RaycastImp).
bool ray_convex(const ConvexData& c, const Vec3& scale, const Vec3& start, const Vec3& dir, Real length, RayHit& hit)
{
    Real enter = 0, exit = DBL_MAX;
    int32_t face = kIndexNone;
    Vec3 normal;
    for (uint32_t f = 0; f < c.face_count; ++f) {
        Vec3 n;
        Real d;
        convex_plane(c, scale, f, n, d);
        const Real den = Vec3::dot(n, dir);
        const Real dist = Vec3::dot(n, start) - d;
        if (dm::abs(den) <= Real(1e-12)) {
            if (dist > 0) return false;
            continue;
        }
        const Real t = -dist / den;
        if (den < 0) {
            if (t > enter) {
                enter = t;
                face = int32_t(f);
                normal = n;
            }
        } else if (t < exit) {
            exit = t;
        }
        if (enter > exit) return false;
    }
    if (enter > length || exit < 0) return false;
    hit.time = enter;
    hit.face_index = face;
    hit.normal = normal;
    return true;
}

// Point (the ray) cast against any support shape inflated by thickness.
bool ray_shape(const SupportShape& shape, const Vec3& start, const Vec3& dir, Real length, Real thickness, RayHit& hit)
{
    SupportShape point;
    point.kind = SupportKind::Point;
    RelativeXf xf;
    xf.t = start;
    GjkCastHit cast;
    if (!core::gjk_cast(shape, point, xf, dir, length, thickness, false, cast)) return false;
    hit.time = cast.initial_overlap ? Real(0) : cast.time;
    hit.normal = cast.normal;
    hit.face_index = kIndexNone;
    return true;
}

// Ray against one triangle (both faces unless cull).
bool ray_triangle(const Triangle& tri, const Vec3& start, const Vec3& dir, Real length, bool cull, Real& out_time,
                  Vec3& out_normal)
{
    const Vec3 e1 = tri.v[1] - tri.v[0], e2 = tri.v[2] - tri.v[0];
    const Vec3 n = Vec3::cross(e1, e2);
    const Real den = Vec3::dot(n, dir);
    if (dm::abs(den) <= Real(1e-12)) return false;
    if (cull && den > 0) return false;
    const Real t = Vec3::dot(n, tri.v[0] - start) / den;
    if (t < 0 || t > length) return false;
    const Vec3 p = start + dir * t;
    const Real slack = Real(-1e-9) * n.size_squared();   // closes the cracks between neighbours
    for (int32_t i = 0; i < 3; ++i) {
        const Vec3 a = tri.v[i], b = tri.v[(i + 1) % 3];
        if (Vec3::dot(Vec3::cross(b - a, p - a), n) < slack) return false;
    }
    out_time = t;
    out_normal = (den > 0 ? -n : n).get_safe_normal(0);
    return true;
}

struct MeshRay {
    const TriangleSource* source;
    Vec3 start, dir;
    Real thickness;
    bool cull;
    bool found;
    RayHit hit;
};

bool visit_ray(void* user, int32_t face, Real* length)
{
    MeshRay& m = *static_cast<MeshRay*>(user);
    Triangle tri;
    if (!m.source->triangle(face, tri)) return true;
    RayHit hit = {};
    bool ok = false;
    if (m.thickness > 0) {
        const Vec3 n = Vec3::cross(tri.v[1] - tri.v[0], tri.v[2] - tri.v[0]);
        if (!(m.cull && Vec3::dot(n, m.dir) > 0)) {
            ok = ray_shape(core::make_triangle_shape(tri.v[0], tri.v[1], tri.v[2]), m.start, m.dir, *length,
                           m.thickness, hit);
        }
    } else {
        ok = ray_triangle(tri, m.start, m.dir, *length, m.cull, hit.time, hit.normal);
    }
    if (ok && (!m.found || hit.time < m.hit.time || (hit.time == m.hit.time && face < m.hit.face_index))) {
        m.found = true;
        m.hit = hit;
        m.hit.face_index = face;
        *length = hit.time;
    }
    return true;
}

struct MeshOverlap {
    const TriangleSource* source;
    SupportShape query;
    RelativeXf xf;
    Real thickness;
    bool want_mtd;
    bool found;
    Real depth;
    Vec3 normal;
};

bool visit_overlap(void* user, int32_t face)
{
    MeshOverlap& m = *static_cast<MeshOverlap*>(user);
    Triangle tri;
    if (!m.source->triangle(face, tri)) return true;
    GjkResult r;
    core::gjk_penetration(core::make_triangle_shape(tri.v[0], tri.v[1], tri.v[2]), m.query, m.xf, m.thickness, r);
    if (r.phi <= 0) {
        if (!m.found || -r.phi > m.depth) {
            m.depth = -r.phi;
            m.normal = r.normal;
        }
        m.found = true;
        return m.want_mtd;   // without MTD the first touch answers
    }
    return true;
}

struct MeshSweep {
    const TriangleSource* source;
    SupportShape query;
    RelativeXf xf;
    Vec3 dir;
    Real thickness;
    bool compute_mtd;
    bool found;
    GjkCastHit hit;
    int32_t face;
    Vec3 face_normal;
};

bool visit_sweep(void* user, int32_t face, Real* length)
{
    MeshSweep& m = *static_cast<MeshSweep*>(user);
    Triangle tri;
    if (!m.source->triangle(face, tri)) return true;
    GjkCastHit hit;
    const Real limit = m.found && m.hit.time <= 0 ? Real(0) : *length;
    if (!core::gjk_cast(core::make_triangle_shape(tri.v[0], tri.v[1], tri.v[2]), m.query, m.xf, m.dir, limit,
                        m.thickness, m.compute_mtd, hit)) {
        return true;
    }
    // Earliest first; the deepest of the initial overlaps; then the lowest face.
    if (!m.found || hit.time < m.hit.time || (hit.time == m.hit.time && face < m.face)) {
        m.found = true;
        m.hit = hit;
        m.face = face;
        m.face_normal = Vec3::cross(tri.v[1] - tri.v[0], tri.v[2] - tri.v[0]).get_safe_normal(0);
        *length = hit.time > 0 ? hit.time : Real(0);
    }
    return true;
}

// FindMostOpposingFace: a sweep that catches an edge or corner reports the face
// there that is most against the motion (the tread of a stair, not its riser),
// whichever way the contact normal leans.
constexpr Real kFaceSearch = Real(0.05);   // cm from the hit point

struct Opposing {
    const TriangleSource* source;
    Vec3 point, dir;
    Real reach;
    Real best;
    int32_t face;
    Vec3 normal;
};

bool visit_opposing(void* user, int32_t face)
{
    Opposing& o = *static_cast<Opposing*>(user);
    Triangle tri;
    if (!o.source->triangle(face, tri)) return true;
    const Vec3 c = core::closest_point_on_triangle(tri.v[0], tri.v[1], tri.v[2], o.point);
    if ((c - o.point).size_squared() > o.reach * o.reach) return true;
    const Vec3 n = Vec3::cross(tri.v[1] - tri.v[0], tri.v[2] - tri.v[0]).get_safe_normal(0);
    const Real dot = Vec3::dot(n, o.dir);
    // A tie keeps the lower face, whatever order the tree gives.
    if (dot < o.best - Real(1e-9) || (dot < o.best + Real(1e-9) && face < o.face)) {
        o.best = dot;
        o.face = face;
        o.normal = n;
    }
    return true;
}

void mesh_opposing_face(const TriangleSource& source, const Vec3& point, const Vec3& dir, Vec3& face_normal,
                        int32_t& face_index)
{
    Opposing o = {&source, point, dir, kFaceSearch, DBL_MAX, kIndexNone, Vec3()};
    const Vec3 pad(kFaceSearch, kFaceSearch, kFaceSearch);
    source.overlap(AABB3{point - pad, point + pad}, &o, visit_opposing);
    if (o.face == kIndexNone) return;
    face_normal = o.normal;
    face_index = o.face;
}

// Box and convex: the planes through the hit point.
void opposing_face(const GeomRef& g, const Vec3& point, const Vec3& dir, Vec3& face_normal, int32_t& face_index)
{
    const Real reach = kFaceSearch + (g.margin > 0 ? g.margin : Real(0));
    Real best = DBL_MAX;
    if (g.type == GeomType::Box) {
        const Vec3 m(g.margin, g.margin, g.margin);
        const Vec3 lo = g.p0 - m, hi = g.p1 + m;
        for (int32_t axis = 0; axis < 3; ++axis) {
            for (int32_t side = 0; side < 2; ++side) {
                if (dm::abs(point[axis] - (side ? hi[axis] : lo[axis])) > reach) continue;
                Vec3 n;
                n[axis] = side ? Real(1) : Real(-1);
                if (Vec3::dot(n, dir) < best) {
                    best = Vec3::dot(n, dir);
                    face_normal = n;
                }
            }
        }
    } else if (g.type == GeomType::Convex && g.data) {
        const Vec3 s = scale_of(g);
        for (uint32_t f = 0; f < g.convex()->face_count; ++f) {
            Vec3 n;
            Real d;
            convex_plane(*g.convex(), s, f, n, d);
            if (dm::abs(Vec3::dot(n, point) - d) > reach) continue;
            if (Vec3::dot(n, dir) < best) {
                best = Vec3::dot(n, dir);
                face_normal = n;
                face_index = int32_t(f);
            }
        }
    }
}

Vec3 face_normal_for(const GeomRef& g, const Vec3& normal, int32_t& face_index)
{
    face_index = kIndexNone;
    if (g.type == GeomType::Box) {
        int32_t axis = 0;
        for (int32_t i = 1; i < 3; ++i) {
            if (dm::abs(normal[i]) > dm::abs(normal[axis])) axis = i;
        }
        Vec3 n;
        n[axis] = normal[axis] < 0 ? Real(-1) : Real(1);
        return n;
    }
    if (g.type == GeomType::Convex && g.data) {
        const Vec3 s = scale_of(g);
        face_index = convex_face_for_normal(*g.convex(), s, normal);
        if (face_index != kIndexNone) {
            Vec3 n;
            Real d;
            convex_plane(*g.convex(), s, uint32_t(face_index), n, d);
            return n;
        }
    }
    return normal;
}

}  // namespace

bool geom_raycast(const GeomRef& g, const Vec3& start, const Vec3& dir, Real length, Real thickness, RayHit& out)
{
    out = RayHit{0, start, -dir, kIndexNone, 0};
    if (!(length >= 0) || !(dir.size_squared() > 0)) return false;
    RayHit hit = {0, start, -dir, kIndexNone, 0};
    switch (g.type) {
    case GeomType::Sphere: {
        if (!core::ray_sphere(g.p0, g.radius + thickness, start, dir, length, hit.time, hit.normal)) return false;
        break;
    }
    case GeomType::Capsule: {
        if (!core::ray_capsule(g.p0, g.p1, g.radius + thickness, start, dir, length, hit.time, hit.normal)) return false;
        break;
    }
    case GeomType::Box:
    case GeomType::Convex: {
        SupportShape shape;
        if (!core::make_support_shape(g, shape)) return false;
        if (shape.margin + thickness > 0) {
            if (!ray_shape(shape, start, dir, length, thickness, hit)) return false;
            if (g.type == GeomType::Convex) face_normal_for(g, hit.normal, hit.face_index);
        } else if (g.type == GeomType::Box) {
            if (!core::ray_box(g.p0, g.p1, start, dir, length, hit.time, hit.normal)) return false;
        } else {
            if (!ray_convex(*g.convex(), shape.scale, start, dir, length, hit)) return false;
        }
        break;
    }
    case GeomType::TriangleMesh:
    case GeomType::HeightField: {
        TriangleSource source;
        if (!core::make_triangle_source(g, source)) return false;
        MeshRay m = {&source, start, dir, thickness, (g.flags & kGeomFlagCullBackfaceRays) != 0, false, {}};
        source.raycast(start, dir, length, Vec3(thickness, thickness, thickness), &m, visit_ray);
        if (!m.found) return false;
        hit = m.hit;
        break;
    }
    }
    if (hit.time <= 0) {
        out.time = 0;
        out.position = start;
        out.normal = -dir;
        out.face_index = hit.face_index;
        return true;
    }
    out.time = hit.time;
    out.normal = hit.normal;
    out.position = start + dir * hit.time - hit.normal * thickness;
    out.face_index = hit.face_index;
    return true;
}

bool geom_overlap(const GeomRef& g, const RigidTransform3& g_tm, const GeomRef& b, const RigidTransform3& b_tm,
                  Real thickness, MTDInfo* out_mtd)
{
    SupportShape query;
    if (!core::make_support_shape(b, query)) return false;
    const RelativeXf xf = relative(g_tm, b_tm);
    Vec3 normal;
    Real depth = 0;
    if (core::is_triangle_geom(g.type)) {
        TriangleSource source;
        if (!core::make_triangle_source(g, source)) return false;
        MeshOverlap m = {&source, query, xf, thickness, out_mtd != nullptr, false, 0, Vec3()};
        AABB3 box = geom_bounds(b);
        RigidTransform3 rel;
        rel.rotation = xf.q;
        rel.translation = xf.t;
        box = box.transformed_aabb(rel);
        box.thicken(thickness > 0 ? thickness : Real(0));
        source.overlap(box, &m, visit_overlap);
        if (!m.found) return false;
        normal = m.normal;
        depth = m.depth;
    } else {
        SupportShape shape;
        if (!core::make_support_shape(g, shape)) return false;
        GjkResult r;
        core::gjk_penetration(shape, query, xf, thickness, r);
        if (r.phi > 0) return false;
        normal = r.normal;
        depth = -r.phi;
    }
    if (out_mtd) {
        out_mtd->normal = g_tm.rotation.rotate_vector(normal);
        out_mtd->penetration = depth;
    }
    return true;
}

bool geom_sweep(const GeomRef& g, const RigidTransform3& g_tm, const GeomRef& b, const RigidTransform3& b_tm,
                const Vec3& dir, Real length, Real thickness, bool compute_mtd, SweepHit& out)
{
    out = SweepHit{0, b_tm.translation, -dir, kIndexNone, 0, -dir};
    if (!(length >= 0) || !(dir.size_squared() > 0)) return false;
    SupportShape query;
    if (!core::make_support_shape(b, query)) return false;
    const RelativeXf xf = relative(g_tm, b_tm);
    const Vec3 local_dir = g_tm.rotation.unrotate_vector(dir);

    GjkCastHit hit;
    int32_t face = kIndexNone;
    Vec3 face_normal;
    if (core::is_triangle_geom(g.type)) {
        TriangleSource source;
        if (!core::make_triangle_source(g, source)) return false;
        MeshSweep m = {&source, query, xf, local_dir, thickness, compute_mtd, false, {}, kIndexNone, Vec3()};
        AABB3 box = geom_bounds(b);
        RigidTransform3 rel;
        rel.rotation = xf.q;
        rel.translation = xf.t;
        box = box.transformed_aabb(rel);
        box.thicken(thickness > 0 ? thickness : Real(0));
        source.raycast(box.center(), local_dir, length, box.extents() * Real(0.5), &m, visit_sweep);
        if (!m.found) return false;
        hit = m.hit;
        face = m.face;
        face_normal = m.face_normal;
        if (!hit.initial_overlap) {
            mesh_opposing_face(source, hit.position - hit.normal * thickness, local_dir, face_normal, face);
        }
    } else {
        SupportShape shape;
        if (!core::make_support_shape(g, shape)) return false;
        if (!core::gjk_cast(shape, query, xf, local_dir, length, thickness, compute_mtd, hit)) return false;
        face_normal = face_normal_for(g, hit.normal, face);
        if (!hit.initial_overlap) {
            opposing_face(g, hit.position - hit.normal * thickness, local_dir, face_normal, face);
        }
    }

    out.face_index = face;
    if (hit.initial_overlap && !compute_mtd) {
        out.time = 0;
        out.position = b_tm.translation;
        out.normal = -dir;
        out.face_normal = -dir;
        return true;
    }
    out.time = hit.time;
    out.normal = g_tm.rotation.rotate_vector(hit.normal);
    out.position = g_tm.transform_position_no_scale(hit.position);
    out.face_normal = g_tm.rotation.rotate_vector(face_normal);
    return true;
}

}  // namespace phys
}  // namespace ages
