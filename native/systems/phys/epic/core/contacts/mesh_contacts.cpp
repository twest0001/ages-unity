// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/Collision/MeshContactGenerator.cpp
//           (GenerateTriangleContacts, PruneAndCorrectContacts, FixContactNormal, FixFeature),
//           Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Collision/ContactTriangles.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: no edge and vertex hash maps. Each triangle carries its three neighbour
// normals and which edges are convex, so a vertex contact is judged by the two
// triangles across its own edges instead of walking the whole fan. Duplicates are
// removed by position, and the result is at most four points per normal direction.

#include "mesh_contacts.hpp"

namespace ages {
namespace phys {

struct ContactScratch {
    uint32_t capacity;     // points that follow this header
    uint32_t _pad0;
};

uint64_t contact_scratch_bytes(uint32_t max_triangles)
{
    return sizeof(ContactScratch) + uint64_t(max_triangles) * 4 * sizeof(core::PairContact);
}

ContactScratch* contact_scratch_init(void* memory, uint64_t bytes)
{
    if (!memory || bytes < sizeof(ContactScratch) || (reinterpret_cast<uintptr_t>(memory) & 7) != 0) return nullptr;
    ContactScratch* s = static_cast<ContactScratch*>(memory);
    const uint64_t points = (bytes - sizeof(ContactScratch)) / sizeof(core::PairContact);
    s->capacity = points > 0x7fffffffu ? 0x7fffffffu : uint32_t(points);
    s->_pad0 = 0;
    return s;
}

namespace core {
namespace {

constexpr Real kFaceNormalDot = Real(0.998);       // p.Chaos...MeshContactNormalThreshold
constexpr Real kEdgeRejectTolerance = Real(0.7);   // ...MeshContactNormalRejectionThreshold
constexpr Real kBackFaceTolerance = Real(1e-6);    // BackFaceCullTolerance
constexpr Real kBarycentricTolerance = Real(1e-3);
constexpr Real kSamePoint2 = Real(0.01);           // 0.1 cm
constexpr Real kSameDirection = Real(0.98);

// Bit e set when p (on the triangle) lies on edge v[e] -> v[(e+1)%3].
uint32_t edges_at(const Triangle& t, const Vec3& p)
{
    const Vec3 n = Vec3::cross(t.v[1] - t.v[0], t.v[2] - t.v[0]);
    const Real area2 = n.size_squared();
    if (!(area2 > 0)) return 0;
    uint32_t mask = 0;
    for (int32_t e = 0; e < 3; ++e) {
        const Vec3 a = t.v[e], b = t.v[(e + 1) % 3];
        if (Vec3::dot(Vec3::cross(b - a, p - a), n) / area2 < kBarycentricTolerance) mask |= 1u << e;
    }
    return mask;
}

// FixContactNormal: keep an edge or vertex normal only inside the range the
// surface allows. False: drop the contact.
bool fix_normal(const Triangle& t, const Vec3& face_normal, PairContact& c)
{
    const Real dot = Vec3::dot(c.normal, face_normal);
    if (dot >= kFaceNormalDot) return true;
    const uint32_t mask = edges_at(t, c.point_a);
    Vec3 corrected = face_normal;
    for (int32_t e = 0; e < 3; ++e) {
        if (!(mask & (1u << e))) continue;
        // Boundary edges collide as faces; so do flat and concave ones.
        if (!(t.has_neighbour & (1u << e))) {
            corrected = face_normal;
            break;
        }
        if (!(t.convex_edges & (1u << e))) continue;
        const Vec3 other = t.neighbour_normal[e];
        const Real faces = Vec3::dot(face_normal, other);
        const Real other_dot = Vec3::dot(c.normal, other);
        const Real least = dot < other_dot ? dot : other_dot;
        if (least >= faces) return true;                       // between the two faces
        if (faces - least > kEdgeRejectTolerance) return false;
        corrected = other_dot > dot ? other : face_normal;
    }
    c.normal = corrected;
    c.point_b = c.point_a + corrected * c.phi;
    c.type = ContactPointType::VertexPlane;
    return true;
}

// Drop duplicates, then keep at most four points for each normal direction.
int32_t compact(PairContact* p, int32_t count)
{
    int32_t n = 0;
    for (int32_t i = 0; i < count; ++i) {
        int32_t same = kIndexNone;
        for (int32_t k = 0; k < n && same == kIndexNone; ++k) {
            if ((p[k].point_b - p[i].point_b).size_squared() < kSamePoint2 &&
                Vec3::dot(p[k].normal, p[i].normal) > kSameDirection) {
                same = k;
            }
        }
        if (same == kIndexNone) {
            p[n++] = p[i];
        } else if (p[i].phi < p[same].phi) {
            p[same] = p[i];
        }
    }
    // Cluster by the first remaining point's normal, in place.
    int32_t out = 0, next = 0;
    while (next < n) {
        const Vec3 normal = p[next].normal;
        int32_t end = next + 1;
        for (int32_t i = next + 1; i < n; ++i) {
            if (Vec3::dot(p[i].normal, normal) > kSameDirection) {
                const PairContact t = p[i];
                p[i] = p[end];
                p[end++] = t;
            }
        }
        const int32_t kept = reduce_contacts(p + next, end - next);
        for (int32_t i = 0; i < kept; ++i) p[out++] = p[next + i];
        next = end;
    }
    return out;
}

struct Collector {
    const TriangleSource* source;
    const SupportShape* shape;
    const RelativeXf* xf;
    const ManifoldSettings* settings;
    Vec3 centre;           // of the shape, in mesh space
    PairContact* points;
    int32_t capacity;
    int32_t count;

    void add(PairContact c, int32_t face)
    {
        c.face_index = face;
        if (count == capacity) {
            count = compact(points, count);
            if (count == capacity) {     // still full: replace the shallowest
                int32_t worst = 0;
                for (int32_t i = 1; i < count; ++i) {
                    if (points[i].phi > points[worst].phi) worst = i;
                }
                if (c.phi < points[worst].phi) points[worst] = c;
                return;
            }
        }
        points[count++] = c;
    }
};

bool visit_triangle(void* user, int32_t face)
{
    Collector& col = *static_cast<Collector*>(user);
    Triangle tri;
    if (!col.source->triangle(face, tri)) return true;
    Vec3 normal = Vec3::cross(tri.v[1] - tri.v[0], tri.v[2] - tri.v[0]).get_safe_normal(0);
    const bool one_sided = (col.settings->flags & kManifoldCullBackFaces) != 0;
    const Real side = Vec3::dot(col.centre - tri.v[0], normal);
    if (one_sided && side < -col.settings->mesh_back_face_cull_tolerance) return true;
    if (!one_sided && side < 0) {
        // Two-sided: judge the contact against the face turned towards the shape.
        normal = -normal;
        tri.convex_edges = 0;
        for (int32_t e = 0; e < 3; ++e) tri.neighbour_normal[e] = -tri.neighbour_normal[e];
    }

    const SupportShape triangle = make_triangle_shape(tri.v[0], tri.v[1], tri.v[2]);
    PairContacts found;
    convex_manifold(triangle, *col.shape, *col.xf, col.settings->cull_distance,
                    (col.settings->flags & kManifoldUseIncremental) != 0, nullptr, found);
    const bool smooth = (col.settings->flags & kManifoldSmoothEdges) != 0;
    int32_t kept = 0;
    for (int32_t i = 0; i < found.count; ++i) {
        PairContact c = found.points[i];
        if (Vec3::dot(c.normal, normal) < -kBackFaceTolerance) continue;
        if (smooth && !fix_normal(tri, normal, c)) continue;
        col.add(c, face);
        ++kept;
    }
    // Everything pointed through the back or off an edge: collide with the face.
    if (kept == 0 && found.count > 0) {
        triangle_face_manifold(triangle, *col.shape, *col.xf, normal, col.settings->cull_distance, found);
        for (int32_t i = 0; i < found.count; ++i) col.add(found.points[i], face);
    }
    return true;
}

}  // namespace

int32_t mesh_contacts(const GeomRef& mesh, const SupportShape& shape, const AABB3& shape_local_bounds,
                      const RelativeXf& xf, const ManifoldSettings& settings, ContactScratch* scratch,
                      PairContact* spare, int32_t spare_capacity, PairContact*& out_points)
{
    out_points = nullptr;
    TriangleSource source;
    if (!make_triangle_source(mesh, source)) return 0;

    Collector col = {&source, &shape, &xf, &settings, xf.point(shape.center()), spare, spare_capacity, 0};
    if (scratch && scratch->capacity > uint32_t(spare_capacity)) {
        col.points = reinterpret_cast<PairContact*>(scratch + 1);
        col.capacity = int32_t(scratch->capacity);
    }

    RigidTransform3 tm;
    tm.rotation = xf.q;
    tm.translation = xf.t;
    AABB3 box = shape_local_bounds.transformed_aabb(tm);
    const Vec3 pad(settings.cull_distance, settings.cull_distance, settings.cull_distance);
    box.min = box.min - pad;
    box.max = box.max + pad;
    source.overlap(box, &col, visit_triangle);

    out_points = col.points;
    return compact(col.points, col.count);
}

}  // namespace core
}  // namespace phys
}  // namespace ages
