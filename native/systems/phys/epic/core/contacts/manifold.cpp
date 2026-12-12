// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/CollisionOneShotManifolds.cpp
//           (box/convex face clipping, capsule and sphere manifolds, point reduction),
//           CollisionOneShotManifoldsMiscShapes.cpp, CollisionResolution.cpp (pair dispatch),
//           Collision/ContactPointsMiscShapes.cpp, Collision/CapsuleConvexContactPoint.cpp,
//           Collision/SphereConvexContactPoint.cpp, Collision/GJKContactPointSwept.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: one face-clipping builder over the support-shape abstraction serves box,
// convex, triangle and capsule pairs; results go to a ManifoldSink.

#include "manifold.hpp"

#include <float.h>

#include "systems/phys/common/dmath64.hpp"
#include "mesh_contacts.hpp"

namespace ages {
namespace phys {
namespace core {
namespace {

constexpr int32_t kMaxFaceVerts = 64;
constexpr int32_t kMaxClipVerts = 2 * kMaxFaceVerts;
// A face supplies the manifold normal only when it is this well aligned with the
// closest-feature normal; otherwise the contact is edge-edge and has one point.
constexpr Real kFaceAlignment = Real(0.995);

struct Face {
    Vec3 v[kMaxFaceVerts];
    int32_t count;
    Vec3 normal;     // outward
    int32_t index;
};

// The surface feature of a shape most aligned with dir (both in the shape's space).
void supporting_face(const SupportShape& s, const Vec3& dir, Face& f)
{
    f.index = kIndexNone;
    switch (s.kind) {
    case SupportKind::Point:
        f.count = 1;
        f.v[0] = s.p0 + dir * s.margin;
        f.normal = dir;
        return;
    case SupportKind::Segment:
        f.count = 2;
        f.v[0] = s.p0 + dir * s.margin;
        f.v[1] = s.p1 + dir * s.margin;
        f.normal = dir;
        return;
    case SupportKind::Triangle: {
        Vec3 n = Vec3::cross(s.p1 - s.p0, s.p2 - s.p0).get_safe_normal(0);
        if (Vec3::dot(n, dir) < 0) n = -n;
        f.count = 3;
        f.v[0] = s.p0;
        f.v[1] = s.p1;
        f.v[2] = s.p2;
        f.normal = n;
        return;
    }
    case SupportKind::Box: {
        int32_t axis = 0;
        for (int32_t i = 1; i < 3; ++i) {
            if (dm::abs(dir[i]) > dm::abs(dir[axis])) axis = i;
        }
        const Vec3 m(s.margin, s.margin, s.margin);
        const Vec3 lo = s.p0 - m, hi = s.p1 + m;
        const int32_t u = (axis + 1) % 3, v = (axis + 2) % 3;
        const bool positive = dir[axis] >= 0;
        const Real us[4] = {lo[u], hi[u], hi[u], lo[u]};
        const Real vs[4] = {lo[v], lo[v], hi[v], hi[v]};
        for (int32_t i = 0; i < 4; ++i) {
            f.v[i][axis] = positive ? hi[axis] : lo[axis];
            f.v[i][u] = us[i];
            f.v[i][v] = vs[i];
        }
        f.count = 4;
        f.normal = Vec3();
        f.normal[axis] = positive ? Real(1) : Real(-1);
        f.index = axis * 2 + (positive ? 0 : 1);
        return;
    }
    case SupportKind::Convex: {
        const ConvexData& c = *s.convex;
        Real best = -DBL_MAX;
        uint32_t face = 0;
        Vec3 best_normal;
        for (uint32_t i = 0; i < c.face_count; ++i) {
            const Vec3 pn(c.planes()[i].n);
            const Vec3 n = Vec3(pn.x / s.scale.x, pn.y / s.scale.y, pn.z / s.scale.z).get_safe_normal(0);
            const Real d = Vec3::dot(n, dir);
            if (d > best) {
                best = d;
                face = i;
                best_normal = n;
            }
        }
        const ConvexFace& cf = c.faces()[face];
        // Faces with more vertices than the clip buffer are thinned evenly.
        const int32_t n = cf.count <= kMaxFaceVerts ? int32_t(cf.count) : kMaxFaceVerts;
        for (int32_t i = 0; i < n; ++i) {
            const uint32_t k = uint32_t(i) * cf.count / uint32_t(n);
            f.v[i] = Vec3(c.vertices()[c.indices()[cf.first + k]]) * s.scale;
        }
        f.count = n;
        f.normal = best_normal;
        f.index = int32_t(face);
        return;
    }
    }
    f.count = 0;
    f.normal = dir;
}

// Sutherland-Hodgman against one plane: keep dot(n, p) <= d. A two-point polygon
// is a segment.
int32_t clip_plane(const Vec3* in, int32_t count, const Vec3& n, Real d, Vec3* out)
{
    int32_t m = 0;
    if (count == 2) {
        const Real d0 = Vec3::dot(n, in[0]) - d, d1 = Vec3::dot(n, in[1]) - d;
        if (d0 > 0 && d1 > 0) return 0;
        out[0] = d0 > 0 ? in[0] + (in[1] - in[0]) * (d0 / (d0 - d1)) : in[0];
        out[1] = d1 > 0 ? in[0] + (in[1] - in[0]) * (d0 / (d0 - d1)) : in[1];
        return 2;
    }
    for (int32_t i = 0; i < count && m < kMaxClipVerts - 1; ++i) {
        const Vec3& a = in[i];
        const Vec3& b = in[(i + 1) % count];
        const Real da = Vec3::dot(n, a) - d, db = Vec3::dot(n, b) - d;
        if (da <= 0) out[m++] = a;
        if ((da < 0 && db > 0) || (da > 0 && db < 0)) out[m++] = a + (b - a) * (da / (da - db));
    }
    return m;
}

// Clip the incident polygon to the reference face's side planes (in place).
int32_t clip_to_face(const Face& ref, Vec3* poly, int32_t count)
{
    Vec3 centre;
    for (int32_t i = 0; i < ref.count; ++i) centre += ref.v[i];
    centre = centre / Real(ref.count);
    Vec3 tmp[kMaxClipVerts];
    for (int32_t i = 0; i < ref.count && count > 0; ++i) {
        const Vec3 a = ref.v[i], b = ref.v[(i + 1) % ref.count];
        Vec3 side = Vec3::cross(b - a, ref.normal).get_safe_normal(Real(1e-20));
        if (side.size_squared() == 0) continue;
        if (Vec3::dot(side, centre - a) > 0) side = -side;
        // A hair of slack keeps coincident edges (stacked boxes) from losing points.
        const Real d = Vec3::dot(side, a) + Real(1e-6);
        count = clip_plane(poly, count, side, d, tmp);
        for (int32_t k = 0; k < count; ++k) poly[k] = tmp[k];
    }
    return count;
}

void add_contact(PairContacts& out, const Vec3& pa, const Vec3& pb, const Vec3& normal, Real phi, int32_t face,
                 ContactPointType type)
{
    if (out.count < PairContacts::kCapacity) out.points[out.count++] = PairContact{pa, pb, normal, phi, face, type};
}

// Two nearly parallel capsules touch along a segment: report its ends.
bool parallel_capsules(const SupportShape& a, const SupportShape& b, const RelativeXf& xf, Real cull, PairContacts& out)
{
    const Vec3 a0 = a.p0, a1 = a.p1, b0 = xf.point(b.p0), b1 = xf.point(b.p1);
    const Vec3 da = a1 - a0, db = b1 - b0;
    const Real la = da.size(), lb = db.size();
    if (!(la > kKindaSmallNumber) || !(lb > kKindaSmallNumber)) return false;
    const Vec3 u = da / la;
    if (dm::abs(Vec3::dot(u, db / lb)) < Real(0.999)) return false;
    Real lo = Vec3::dot(b0 - a0, u), hi = Vec3::dot(b1 - a0, u);
    if (lo > hi) {
        const Real t = lo;
        lo = hi;
        hi = t;
    }
    if (lo < 0) lo = 0;
    if (hi > la) hi = la;
    if (!(hi - lo > kKindaSmallNumber)) return false;
    const Real ts[2] = {lo, hi};
    for (int32_t i = 0; i < 2; ++i) {
        const Vec3 on_a = a0 + u * ts[i];
        const Real s = Vec3::dot(on_a - b0, db) / db.size_squared();
        const Vec3 on_b = b0 + db * (s < 0 ? Real(0) : (s > 1 ? Real(1) : s));
        const Vec3 d = on_b - on_a;
        const Real dist = d.size();
        if (!(dist > kKindaSmallNumber)) return false;
        const Vec3 n = d / dist;
        const Real phi = dist - a.margin - b.margin;
        if (phi <= cull) {
            add_contact(out, on_a + n * a.margin, on_b - n * b.margin, n, phi, kIndexNone, ContactPointType::EdgeEdge);
        }
    }
    return true;
}

}  // namespace

void triangle_face_manifold(const SupportShape& a, const SupportShape& b, const RelativeXf& xf, const Vec3& normal,
                            Real cull, PairContacts& out)
{
    out.count = 0;
    Face ref, incident;
    supporting_face(a, normal, ref);
    ref.normal = normal;
    supporting_face(b, xf.q.unrotate_vector(-normal), incident);
    Vec3 poly[kMaxClipVerts];
    int32_t n = incident.count;
    for (int32_t i = 0; i < n; ++i) poly[i] = xf.point(incident.v[i]);
    n = clip_to_face(ref, poly, n);
    PairContact points[kMaxClipVerts];
    int32_t m = 0;
    for (int32_t i = 0; i < n; ++i) {
        const Real sep = Vec3::dot(poly[i] - ref.v[0], normal);
        if (sep > cull) continue;
        points[m++] = PairContact{poly[i] - normal * sep, poly[i], normal, sep, kIndexNone,
                                  ContactPointType::PlaneVertex};
    }
    m = reduce_contacts(points, m);
    for (int32_t i = 0; i < m; ++i) out.points[out.count++] = points[i];
}

int32_t reduce_contacts(PairContact* p, int32_t count)
{
    if (count <= kMaxManifoldPoints) return count;
    int32_t pick[4];
    // 1: deepest. 2: furthest from it. 3 and 4: largest area on each side.
    pick[0] = 0;
    for (int32_t i = 1; i < count; ++i) {
        if (p[i].phi < p[pick[0]].phi - Real(1e-6)) pick[0] = i;
    }
    pick[1] = pick[0] == 0 ? 1 : 0;
    Real best = -1;
    for (int32_t i = 0; i < count; ++i) {
        const Real d = (p[i].point_a - p[pick[0]].point_a).size_squared();
        if (i != pick[0] && d > best + Real(1e-9)) {
            best = d;
            pick[1] = i;
        }
    }
    const Vec3 n = p[pick[0]].normal;
    const Vec3 a = p[pick[0]].point_a, b = p[pick[1]].point_a;
    pick[2] = pick[3] = kIndexNone;
    Real hi = Real(1e-9), lo = Real(-1e-9);
    for (int32_t i = 0; i < count; ++i) {
        if (i == pick[0] || i == pick[1]) continue;
        const Real area = Vec3::dot(Vec3::cross(b - a, p[i].point_a - a), n);
        if (area > hi) {
            hi = area;
            pick[2] = i;
        } else if (area < lo) {
            lo = area;
            pick[3] = i;
        }
    }
    PairContact kept[4];
    int32_t m = 0;
    for (int32_t i = 0; i < 4; ++i) {
        if (pick[i] != kIndexNone) kept[m++] = p[pick[i]];
    }
    for (int32_t i = 0; i < m; ++i) p[i] = kept[i];
    return m;
}

void convex_manifold(const SupportShape& a, const SupportShape& b, const RelativeXf& xf, Real cull, bool single_point,
                     GjkWarmStart* warm, PairContacts& out)
{
    out.count = 0;
    GjkResult r;
    gjk_penetration(a, b, xf, 0, r, warm);
    if (r.phi > cull) return;

    const bool point_pair = a.kind == SupportKind::Point || b.kind == SupportKind::Point;
    if (!single_point && !point_pair) {
        if (a.kind == SupportKind::Segment && b.kind == SupportKind::Segment) {
            if (parallel_capsules(a, b, xf, cull, out) && out.count > 0) return;
            out.count = 0;
        } else {
            Face fa, fb;
            supporting_face(a, r.normal, fa);
            supporting_face(b, xf.q.unrotate_vector(-r.normal), fb);
            for (int32_t i = 0; i < fb.count; ++i) fb.v[i] = xf.point(fb.v[i]);
            fb.normal = xf.q.rotate_vector(fb.normal);

            const Real da = fa.count >= 3 ? Vec3::dot(fa.normal, r.normal) : Real(-2);
            const Real db = fb.count >= 3 ? -Vec3::dot(fb.normal, r.normal) : Real(-2);
            // Prefer A's face unless B's is clearly better, so the choice is stable.
            const bool ref_is_a = da >= db - Real(1e-6);
            if ((ref_is_a ? da : db) >= kFaceAlignment) {
                const Face& ref = ref_is_a ? fa : fb;
                const Face& incident = ref_is_a ? fb : fa;
                Vec3 poly[kMaxClipVerts];
                int32_t n = incident.count;
                for (int32_t i = 0; i < n; ++i) poly[i] = incident.v[i];
                n = clip_to_face(ref, poly, n);

                PairContact points[kMaxClipVerts];
                int32_t m = 0;
                const Vec3 normal = ref_is_a ? ref.normal : -ref.normal;
                for (int32_t i = 0; i < n; ++i) {
                    const Real sep = Vec3::dot(poly[i] - ref.v[0], ref.normal);
                    if (sep > cull) continue;
                    bool duplicate = false;
                    for (int32_t k = 0; k < m && !duplicate; ++k) {
                        const Vec3& other = ref_is_a ? points[k].point_b : points[k].point_a;
                        duplicate = (other - poly[i]).size_squared() < Real(1e-8);
                    }
                    if (duplicate) continue;
                    const Vec3 projected = poly[i] - ref.normal * sep;
                    points[m++] = PairContact{ref_is_a ? projected : poly[i], ref_is_a ? poly[i] : projected, normal, sep,
                                              ref.index, ContactPointType::VertexPlane};
                }
                m = reduce_contacts(points, m);
                for (int32_t i = 0; i < m; ++i) out.points[out.count++] = points[i];
            }
        }
    }
    if (out.count == 0) {
        add_contact(out, r.point_a, r.point_b, r.normal, r.phi, kIndexNone, ContactPointType::VertexPlane);
    }
}

}  // namespace core

namespace {

using core::PairContact;
using core::PairContacts;
using core::RelativeXf;
using core::SupportShape;

ContactPointf to_contact_point(const PairContact& c, const RelativeXf& xf)
{
    ContactPointf p = {};
    p.shape_contact_points[0] = Vec3f(c.point_a);
    p.shape_contact_points[1] = Vec3f(xf.inverse_point(c.point_b));
    // In shape 1's space, from 1 towards 0.
    p.shape_contact_normal = Vec3f(xf.q.unrotate_vector(-c.normal));
    p.phi = RealSingle(c.phi);
    p.face_index = c.face_index;
    p.contact_type = c.type;
    return p;
}

RelativeXf relative(const RigidTransform3& a, const RigidTransform3& b)
{
    RelativeXf xf;
    xf.q = a.rotation.inverse() * b.rotation;
    xf.t = a.rotation.unrotate_vector(b.translation - a.translation);
    return xf;
}

}  // namespace

bool generate_manifold(const GeomRef& a, const RigidTransform3& a_tm, const GeomRef& b, const RigidTransform3& b_tm,
                       const ManifoldSettings& settings, GjkWarmStart* warm, ContactScratch* scratch, ManifoldSink& out)
{
    const bool a_mesh = core::is_triangle_geom(a.type);
    const bool b_mesh = core::is_triangle_geom(b.type);
    if (a_mesh && b_mesh) return false;   // meshes are static or kinematic: no mesh-mesh contacts

    if (a_mesh || b_mesh) {
        // The mesh is always A inside; swap the points back if the caller had it second.
        const GeomRef& mesh = a_mesh ? a : b;
        const GeomRef& convex = a_mesh ? b : a;
        const RelativeXf xf = relative(a_mesh ? a_tm : b_tm, a_mesh ? b_tm : a_tm);
        SupportShape shape;
        if (!core::make_support_shape(convex, shape)) return false;
        PairContact spare[32];
        PairContact* points = nullptr;
        const int32_t n = core::mesh_contacts(mesh, shape, geom_bounds(convex), xf, settings, scratch, spare, 32, points);
        for (int32_t i = 0; i < n; ++i) {
            ContactPointf p = to_contact_point(points[i], xf);
            if (!a_mesh) {
                const Vec3f swap = p.shape_contact_points[0];
                p.shape_contact_points[0] = p.shape_contact_points[1];
                p.shape_contact_points[1] = swap;
                // Shape 1 is now the mesh: the normal runs from the mesh to the convex, in mesh space.
                p.shape_contact_normal = Vec3f(points[i].normal);
            }
            out.add(p);
        }
        return n > 0;
    }

    SupportShape sa, sb;
    if (!core::make_support_shape(a, sa) || !core::make_support_shape(b, sb)) return false;
    const RelativeXf xf = relative(a_tm, b_tm);
    PairContacts contacts;
    core::convex_manifold(sa, sb, xf, settings.cull_distance, (settings.flags & kManifoldUseIncremental) != 0, warm,
                          contacts);
    for (int32_t i = 0; i < contacts.count; ++i) out.add(to_contact_point(contacts.points[i], xf));
    return contacts.count > 0;
}

namespace {

struct SweptMesh {
    const core::TriangleSource* source;
    SupportShape moving;
    RelativeXf xf;
    Vec3 dir;
    Real ignore, target, length;
    bool found;
    Real time;
    core::GjkCastHit hit;
    int32_t face;
};

// First time the penetration reaches target, ignoring contacts already shallower
// than ignore.
bool swept_pair(const SupportShape& fixed, const SupportShape& moving, const RelativeXf& xf, const Vec3& dir,
                Real length, Real ignore, Real target, Real& out_time, core::GjkCastHit& hit)
{
    if (!core::gjk_cast(fixed, moving, xf, dir, length, 0, true, hit)) return false;
    if (hit.initial_overlap) {
        if (-hit.time <= ignore) return false;
        out_time = 0;
        return true;
    }
    const Real closing = -Vec3::dot(dir, hit.normal);
    if (!(closing > Real(1e-6))) return false;
    out_time = hit.time + target / closing;
    return out_time <= length;
}

bool visit_swept(void* user, int32_t face, Real* length)
{
    SweptMesh& m = *static_cast<SweptMesh*>(user);
    core::Triangle tri;
    if (!m.source->triangle(face, tri)) return true;
    // One-sided: only surfaces approached from the front stop the sweep.
    if (Vec3::dot(Vec3::cross(tri.v[1] - tri.v[0], tri.v[2] - tri.v[0]), m.dir) >= 0) return true;
    Real time;
    core::GjkCastHit hit;
    const SupportShape shape = core::make_triangle_shape(tri.v[0], tri.v[1], tri.v[2]);
    if (!swept_pair(shape, m.moving, m.xf, m.dir, m.length, m.ignore, m.target, time, hit)) return true;
    if (!m.found || time < m.time || (time == m.time && face < m.face)) {
        m.found = true;
        m.time = time;
        m.hit = hit;
        m.face = face;
        if (!hit.initial_overlap && hit.time < *length) *length = hit.time;
    }
    return true;
}

}  // namespace

bool generate_swept_contact(const GeomRef& a, const RigidTransform3& a_start, const RigidTransform3& a_end,
                            const GeomRef& b, const RigidTransform3& b_tm, Real ignore_penetration,
                            Real target_penetration, ContactPoint& out, Real& out_toi)
{
    SupportShape moving;
    if (!core::make_support_shape(a, moving)) return false;
    const Vec3 delta = a_end.translation - a_start.translation;
    const Real length = delta.size();
    if (!(length > kKindaSmallNumber)) return false;

    // B stays; A (moving) is placed in B's space and swept.
    RigidTransform3 rotated = a_end;
    rotated.translation = a_start.translation;
    const RelativeXf xf = relative(b_tm, rotated);
    const Vec3 dir = b_tm.rotation.unrotate_vector(delta / length);

    Real time = 0;
    core::GjkCastHit hit;
    int32_t face = kIndexNone;
    if (core::is_triangle_geom(b.type)) {
        core::TriangleSource source;
        if (!core::make_triangle_source(b, source)) return false;
        SweptMesh m = {&source, moving, xf, dir, ignore_penetration, target_penetration, length, false, 0, {}, kIndexNone};
        AABB3 box = geom_bounds(a);
        RigidTransform3 rel;
        rel.rotation = xf.q;
        rel.translation = xf.t;
        box = box.transformed_aabb(rel);
        source.raycast(box.center(), dir, length, box.extents() * Real(0.5), &m, visit_swept);
        if (!m.found) return false;
        time = m.time;
        hit = m.hit;
        face = m.face;
    } else {
        SupportShape fixed;
        if (!core::make_support_shape(b, fixed)) return false;
        if (!swept_pair(fixed, moving, xf, dir, length, ignore_penetration, target_penetration, time, hit)) return false;
    }

    // Shape 0 is A (the mover) at the time of impact, shape 1 is B.
    RelativeXf at = xf;
    at.t = xf.t + dir * time;
    const Vec3 on_b = hit.position;
    const Real phi = hit.initial_overlap ? hit.time : -(target_penetration);
    const Vec3 on_a = on_b + hit.normal * phi;
    out = ContactPoint();
    out.shape_contact_points[0] = at.inverse_point(on_a);
    out.shape_contact_points[1] = on_b;
    out.shape_contact_normal = hit.normal;
    out.phi = phi;
    out.face_index = face;
    out.contact_type = ContactPointType::VertexPlane;
    out_toi = time / length;
    return true;
}

}  // namespace phys
}  // namespace ages
