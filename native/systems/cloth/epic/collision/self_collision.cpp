// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/PBDTriangleMeshCollisions.cpp,
//   PBDCollisionSpringConstraintsBase.cpp, PBDTriangleMeshIntersections.cpp, PBDSelfCollisionSphereConstraints.cpp,
//   TriangleMesh.cpp (PointProximityQuery, EdgeIntersectionQuery)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// What differs from 5.9:
//  - The hierarchical spatial hash is one uniform grid. A triangle is filed once,
//    under the cell of its bounds centre, and the cell is large enough that a point
//    query only needs the 27 neighbouring cells.
//  - Contacts are not appended under a lock. Every vertex (and every edge, for
//    intersections) owns fixed slots, so results do not depend on the worker count
//    and there is nothing to merge. Overflow keeps the nearest (for
//    intersections, the lowest triangle indices).
//  - Contour minimisation uses the local gradient of each intersection (5.9 with
//    global intersection analysis off). Global intersection analysis (contour
//    building and flood fill), face collision layers, thickness weight maps and
//    the kinematic-collider triangle mesh are not ported.
#include <stddef.h>

#include "self_collision.hpp"

#include "collision_math.hpp"
#include "ages/core/host.hpp"

namespace ages {
namespace cloth {

namespace {

constexpr int32_t kContactsPerVertex = 3;        // 5.9 MaxConnectionsPerPoint
constexpr int32_t kSpherePartners = 8;           // partners with a higher index
constexpr int32_t kIntersectionsPerEdge = 3;     // 5.9 PreallocatedIntersectionsPerEdge
constexpr int32_t kDisableNeighborDistance = 5;  // 5.9 DefaultSelfCollisionDisableNeighborDistance
constexpr Real kSelfStiffness = Real(0.5);       // 5.9 BackCompatStiffness
constexpr Real kExtraThickness = Real(1.5);      // 5.9 ExtraThicknessMult
constexpr Real kIntersectionMaxDelta = Real(0.01);  // 5.9 Chaos_TriangleIntersections_MaxDelta
constexpr Real kRegularizeEpsilonSq = Real(1);
constexpr uint32_t kGrain = 64;

struct Contact {
    int32_t tri;
    Real bary[3];
    Real dist_sq;
    uint32_t flip;
};

struct Intersection {
    Vec3 gradient;
    int32_t face;
};

struct Grid {
    int32_t* head;     // table_size entries, -1 = empty
    int32_t* next;     // one per item
    int32_t* cells;    // 3 per item
    uint32_t mask;
    Real inv_cell;
};

}  // namespace

struct SelfCollision {
    Host host;
    SelfCollisionSettings settings;
    Vec3 up;
    Parallel parallel;
    LodView lod;
    int32_t particle_count;
    int32_t triangle_count;
    int32_t edge_count;
    uint32_t record_debug;

    int32_t* ring_offsets;      // particle_count + 1; sorted neighbour ids per vertex
    int32_t* ring;
    int32_t* edge_faces;        // 2 per edge, -1 = none

    Grid triangles;
    Grid points;
    Real half_extent;           // largest half extent of a triangle's bounds, this init

    Contact* contacts;          // kContactsPerVertex per vertex
    uint8_t* contact_counts;
    int32_t* partners;          // kSpherePartners per vertex
    uint8_t* partner_counts;
    Intersection* intersections;  // kIntersectionsPerEdge per edge
    uint8_t* intersection_counts;
    Vec3* debug_ends;           // 2 per contact slot
};

namespace {

int32_t cell_of(Real value, Real inv_cell)
{
    const Real scaled = rclamp(value * inv_cell, Real(-1.0e6), Real(1.0e6));
    int32_t k = static_cast<int32_t>(scaled);
    if (static_cast<Real>(k) > scaled) {
        --k;
    }
    return k;
}

uint32_t cell_hash(int32_t a, int32_t b, int32_t c)
{
    return (static_cast<uint32_t>(a) * 73856093u) ^ (static_cast<uint32_t>(b) * 19349663u) ^
           (static_cast<uint32_t>(c) * 83492791u);
}

void grid_clear(Grid& g)
{
    for (uint32_t i = 0; i <= g.mask; ++i) {
        g.head[i] = -1;
    }
}

// Items are inserted from the highest index down, so every bucket lists them in
// ascending order.
void grid_insert(Grid& g, int32_t item, const Vec3& p)
{
    int32_t* cell = g.cells + 3 * item;
    cell[0] = cell_of(p.x, g.inv_cell);
    cell[1] = cell_of(p.y, g.inv_cell);
    cell[2] = cell_of(p.z, g.inv_cell);
    const uint32_t slot = cell_hash(cell[0], cell[1], cell[2]) & g.mask;
    g.next[item] = g.head[slot];
    g.head[slot] = item;
}

// Calls f(item) for every item filed in cells [lo, hi]; each item at most once.
template <class F>
void grid_visit(const Grid& g, const int32_t lo[3], const int32_t hi[3], F&& f)
{
    for (int32_t a = lo[0]; a <= hi[0]; ++a) {
        for (int32_t b = lo[1]; b <= hi[1]; ++b) {
            for (int32_t c = lo[2]; c <= hi[2]; ++c) {
                for (int32_t i = g.head[cell_hash(a, b, c) & g.mask]; i >= 0; i = g.next[i]) {
                    const int32_t* cell = g.cells + 3 * i;
                    if (cell[0] == a && cell[1] == b && cell[2] == c) {
                        f(i);
                    }
                }
            }
        }
    }
}

void cell_range(const Grid& g, const Vec3& lo_point, const Vec3& hi_point, int32_t lo[3], int32_t hi[3])
{
    lo[0] = cell_of(lo_point.x, g.inv_cell);
    lo[1] = cell_of(lo_point.y, g.inv_cell);
    lo[2] = cell_of(lo_point.z, g.inv_cell);
    hi[0] = cell_of(hi_point.x, g.inv_cell);
    hi[1] = cell_of(hi_point.y, g.inv_cell);
    hi[2] = cell_of(hi_point.z, g.inv_cell);
    for (int axis = 0; axis < 3; ++axis) {
        if (hi[axis] - lo[axis] > 7) {
            hi[axis] = lo[axis] + 7;   // a wildly stretched edge: bounded work
        }
    }
}

Vec3 vmin(const Vec3& a, const Vec3& b) { return Vec3(rmin(a.x, b.x), rmin(a.y, b.y), rmin(a.z, b.z)); }
Vec3 vmax(const Vec3& a, const Vec3& b) { return Vec3(rmax(a.x, b.x), rmax(a.y, b.y), rmax(a.z, b.z)); }

bool face_normal(const Vec3& p0, const Vec3& p1, const Vec3& p2, Vec3& out)
{
    const Vec3 n = Vec3::cross(p1 - p0, p2 - p0);
    const Real size_sq = n.size_squared();
    if (!(size_sq > Real(1.e-8))) {
        return false;
    }
    out = n / rsqrt_of(size_sq);
    return true;
}

void barycentric(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& q, Real out[3])
{
    const Vec3 p10 = p1 - p0;
    const Vec3 p20 = p2 - p0;
    const Vec3 pq0 = q - p0;
    const Real size10 = p10.size_squared();
    const Real size20 = p20.size_squared();
    const Real sides = Vec3::dot(p10, p20);
    const Real proj1 = Vec3::dot(pq0, p10);
    const Real proj2 = Vec3::dot(pq0, p20);
    const Real denom = size10 * size20 - sides * sides;
    if (!(rabs(denom) > Real(1.e-12))) {
        out[0] = 1;
        out[1] = 0;
        out[2] = 0;
        return;
    }
    out[1] = (size20 * proj1 - sides * proj2) / denom;
    out[2] = (size10 * proj2 - sides * proj1) / denom;
    out[0] = Real(1) - out[1] - out[2];
}

bool in_ring(const SelfCollision& s, int32_t vertex, int32_t other)
{
    int32_t lo = s.ring_offsets[vertex];
    int32_t hi = s.ring_offsets[vertex + 1];
    while (lo < hi) {
        const int32_t mid = lo + (hi - lo) / 2;
        if (s.ring[mid] == other) {
            return true;
        }
        if (s.ring[mid] < other) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return false;
}

// ---- detection ---------------------------------------------------------------

struct DetectJob {
    SelfCollision* self;
    const ParticlesRange* particles;
};

void detect_proximities(void* user, uint32_t, uint32_t begin, uint32_t end, uint32_t)
{
    const DetectJob& job = *static_cast<const DetectJob*>(user);
    SelfCollision& s = *job.self;
    const ParticlesRange& particles = *job.particles;
    const Tri* tris = s.lod.mesh.elements.data;
    const Vec3* rest = s.lod.positions.count >= s.particle_count ? s.lod.positions.data : nullptr;
    const Real thickness = s.settings.thickness;
    const Real radius = thickness * kExtraThickness * Real(2);   // point + triangle
    const Real radius_sq = radius * radius;
    const Real rest_sq = (thickness * Real(2)) * (thickness * Real(2));

    for (uint32_t v = begin; v < end; ++v) {
        const int32_t i = static_cast<int32_t>(v);
        s.contact_counts[i] = 0;
        if (particles.inv_m[i] == 0) {
            continue;
        }
        const Vec3 p = particles.x[i];
        if (!vfinite(p)) {
            continue;
        }
        Contact best[kContactsPerVertex] = {};
        int32_t count = 0;
        int32_t lo[3];
        int32_t hi[3];
        lo[0] = cell_of(p.x, s.triangles.inv_cell) - 1;
        lo[1] = cell_of(p.y, s.triangles.inv_cell) - 1;
        lo[2] = cell_of(p.z, s.triangles.inv_cell) - 1;
        hi[0] = lo[0] + 2;
        hi[1] = lo[1] + 2;
        hi[2] = lo[2] + 2;
        grid_visit(s.triangles, lo, hi, [&](int32_t t) {
            const int32_t a = tris[t].v[0];
            const int32_t b = tris[t].v[1];
            const int32_t c = tris[t].v[2];
            if (a == i || b == i || c == i || in_ring(s, i, a) || in_ring(s, i, b) || in_ring(s, i, c)) {
                return;
            }
            const Vec3 p0 = particles.x[a];
            const Vec3 p1 = particles.x[b];
            const Vec3 p2 = particles.x[c];
            Vec3 n;
            if (!face_normal(p0, p1, p2, n)) {
                return;
            }
            const Vec3 on_plane = p - n * Vec3::dot(p - p0, n);
            const Vec3 closest = closest_point_on_triangle(on_plane, p0, p1, p2, p);
            const Real dist_sq = (p - closest).size_squared();
            if (!(dist_sq <= radius_sq)) {
                return;
            }
            Contact contact = {};
            contact.tri = t;
            barycentric(p0, p1, p2, closest, contact.bary);
            contact.dist_sq = dist_sq;
            contact.flip = Vec3::dot(p - closest, n) < 0 ? 1u : 0u;   // is the point behind the face
            int32_t at = count;
            while (at > 0 && (dist_sq < best[at - 1].dist_sq ||
                              (dist_sq == best[at - 1].dist_sq && t < best[at - 1].tri))) {
                --at;
            }
            if (at >= kContactsPerVertex) {
                return;
            }
            const int32_t last = count < kContactsPerVertex ? count : kContactsPerVertex - 1;
            for (int32_t k = last; k > at; --k) {
                best[k] = best[k - 1];
            }
            best[at] = contact;
            if (count < kContactsPerVertex) {
                ++count;
            }
        });

        // The nearest were kept; apply them in triangle order (colliders.hpp).
        for (int32_t k = 1; k < count; ++k) {
            const Contact moved = best[k];
            int32_t at = k;
            while (at > 0 && best[at - 1].tri > moved.tri) {
                best[at] = best[at - 1];
                --at;
            }
            best[at] = moved;
        }

        int32_t kept = 0;
        for (int32_t k = 0; k < count; ++k) {
            const Tri& tri = tris[best[k].tri];
            if (rest) {
                // Pairs already this close in the reference pose are not collisions.
                const Vec3 diff = rest[i] - rest[tri.v[0]] * best[k].bary[0] - rest[tri.v[1]] * best[k].bary[1] -
                                  rest[tri.v[2]] * best[k].bary[2];
                if (diff.size_squared() < rest_sq) {
                    continue;
                }
            }
            const int32_t slot = i * kContactsPerVertex + kept;
            s.contacts[slot] = best[k];
            if (s.record_debug) {
                s.debug_ends[2 * slot] = p;
                s.debug_ends[2 * slot + 1] = particles.x[tri.v[0]] * best[k].bary[0] +
                                             particles.x[tri.v[1]] * best[k].bary[1] +
                                             particles.x[tri.v[2]] * best[k].bary[2];
            }
            ++kept;
        }
        s.contact_counts[i] = static_cast<uint8_t>(kept);
    }
}

void detect_spheres(void* user, uint32_t, uint32_t begin, uint32_t end, uint32_t)
{
    const DetectJob& job = *static_cast<const DetectJob*>(user);
    SelfCollision& s = *job.self;
    const ParticlesRange& particles = *job.particles;
    const Vec3* rest = s.lod.positions.count >= s.particle_count ? s.lod.positions.data : nullptr;
    const Real diameter = s.settings.sphere_radius * Real(2);
    const Real diameter_sq = diameter * diameter;
    const Real cull = diameter * rmax(s.settings.sphere_radius_cull_multiplier, Real(0));
    const Real cull_sq = cull * cull;

    for (uint32_t v = begin; v < end; ++v) {
        const int32_t i = static_cast<int32_t>(v);
        s.partner_counts[i] = 0;
        const Vec3 p = particles.x[i];
        if (!vfinite(p)) {
            continue;
        }
        int32_t best[kSpherePartners] = {};
        Real best_sq[kSpherePartners] = {};
        int32_t count = 0;
        int32_t lo[3];
        int32_t hi[3];
        lo[0] = cell_of(p.x, s.points.inv_cell) - 1;
        lo[1] = cell_of(p.y, s.points.inv_cell) - 1;
        lo[2] = cell_of(p.z, s.points.inv_cell) - 1;
        hi[0] = lo[0] + 2;
        hi[1] = lo[1] + 2;
        hi[2] = lo[2] + 2;
        grid_visit(s.points, lo, hi, [&](int32_t j) {
            if (j <= i || particles.inv_m[i] + particles.inv_m[j] < Real(1.e-7)) {
                return;
            }
            const Real dist_sq = (particles.x[j] - p).size_squared();
            if (!(dist_sq < diameter_sq)) {
                return;
            }
            if (rest && (rest[i] - rest[j]).size_squared() < cull_sq) {
                return;
            }
            int32_t at = count;
            while (at > 0 && (dist_sq < best_sq[at - 1] || (dist_sq == best_sq[at - 1] && j < best[at - 1]))) {
                --at;
            }
            if (at >= kSpherePartners) {
                return;
            }
            const int32_t last = count < kSpherePartners ? count : kSpherePartners - 1;
            for (int32_t k = last; k > at; --k) {
                best[k] = best[k - 1];
                best_sq[k] = best_sq[k - 1];
            }
            best[at] = j;
            best_sq[at] = dist_sq;
            if (count < kSpherePartners) {
                ++count;
            }
        });
        for (int32_t k = 0; k < count; ++k) {
            s.partners[i * kSpherePartners + k] = best[k];
        }
        s.partner_counts[i] = static_cast<uint8_t>(count);
    }
}

// 5.9 ContourMinimization::BuildLocalContourMinimizationIntersection.
Vec3 contour_gradient(const SelfCollision& s, const ParticlesRange& particles, int32_t edge, const Vec3& face_n)
{
    const Tri* tris = s.lod.mesh.elements.data;
    const int32_t e0 = s.lod.mesh.edges[2 * edge];
    const int32_t e1 = s.lod.mesh.edges[2 * edge + 1];
    const Vec3 edge_dir = particles.x[e1] - particles.x[e0];
    const Real edge_dot_n = Vec3::dot(edge_dir, face_n);
    Vec3 gradient(0);
    if (!(rabs(edge_dot_n) >= kSmallNumber)) {
        return gradient;
    }
    const Vec3 n_over = face_n * (Real(1) / edge_dot_n);
    for (int side = 0; side < 2; ++side) {
        const int32_t f = s.edge_faces[2 * edge + side];
        if (f < 0) {
            continue;
        }
        const int32_t* fv = tris[f].v;
        Vec3 n_i;
        if (!face_normal(particles.x[fv[0]], particles.x[fv[1]], particles.x[fv[2]], n_i)) {
            continue;
        }
        Vec3 r = Vec3::cross(face_n, n_i);
        const Real r_sq = r.size_squared();
        if (!(r_sq > Real(1.e-8))) {
            continue;
        }
        r = r / rsqrt_of(r_sq);
        // r must point from the edge into the adjacent face.
        const int local0 = fv[0] == e0 ? 0 : (fv[1] == e0 ? 1 : 2);
        const bool flipped = fv[(local0 + 1) % 3] != e1;
        const Real test = (Vec3::dot(face_n, n_i) * Vec3::dot(n_i, edge_dir) - Vec3::dot(face_n, edge_dir)) *
                          (flipped ? Real(-1) : Real(1));
        if (test < 0) {
            r = -r;
        }
        gradient += r - n_over * (Real(2) * Vec3::dot(edge_dir, r));
    }
    return gradient;
}

void detect_intersections(void* user, uint32_t, uint32_t begin, uint32_t end, uint32_t)
{
    const DetectJob& job = *static_cast<const DetectJob*>(user);
    SelfCollision& s = *job.self;
    const ParticlesRange& particles = *job.particles;
    const Tri* tris = s.lod.mesh.elements.data;

    for (uint32_t e = begin; e < end; ++e) {
        s.intersection_counts[e] = 0;
        const int32_t e0 = s.lod.mesh.edges[2 * e];
        const int32_t e1 = s.lod.mesh.edges[2 * e + 1];
        if (e0 < 0 || e1 < 0 || e0 >= s.particle_count || e1 >= s.particle_count ||
            (particles.inv_m[e0] == 0 && particles.inv_m[e1] == 0)) {
            continue;
        }
        const Vec3 a = particles.x[e0];
        const Vec3 b = particles.x[e1];
        if (!vfinite(a) || !vfinite(b)) {
            continue;
        }
        int32_t faces[kIntersectionsPerEdge] = {};
        int32_t count = 0;
        const Vec3 pad(s.half_extent);
        int32_t lo[3];
        int32_t hi[3];
        cell_range(s.triangles, vmin(a, b) - pad, vmax(a, b) + pad, lo, hi);
        grid_visit(s.triangles, lo, hi, [&](int32_t t) {
            const int32_t* v = tris[t].v;
            for (int k = 0; k < 3; ++k) {
                if (v[k] == e0 || v[k] == e1) {
                    return;
                }
            }
            const Vec3 p0 = particles.x[v[0]];
            const Vec3 p1 = particles.x[v[1]];
            const Vec3 p2 = particles.x[v[2]];
            Vec3 n;
            if (!face_normal(p0, p1, p2, n)) {
                return;
            }
            const Real d0 = Vec3::dot(a - p0, n);
            const Real d1 = Vec3::dot(b - p0, n);
            if ((d0 > 0 && d1 > 0) || (d0 < 0 && d1 < 0) || d0 == d1) {
                return;
            }
            const Vec3 hit = a + (b - a) * (d0 / (d0 - d1));
            Real bary[3] = {};
            barycentric(p0, p1, p2, hit, bary);
            if (bary[0] < 0 || bary[1] < 0 || bary[2] < 0) {
                return;
            }
            int32_t at = count;
            while (at > 0 && t < faces[at - 1]) {
                --at;
            }
            if (at >= kIntersectionsPerEdge) {
                return;
            }
            const int32_t last = count < kIntersectionsPerEdge ? count : kIntersectionsPerEdge - 1;
            for (int32_t k = last; k > at; --k) {
                faces[k] = faces[k - 1];
            }
            faces[at] = t;
            if (count < kIntersectionsPerEdge) {
                ++count;
            }
        });
        for (int32_t k = 0; k < count; ++k) {
            const int32_t* v = tris[faces[k]].v;
            Vec3 n;
            face_normal(particles.x[v[0]], particles.x[v[1]], particles.x[v[2]], n);
            Intersection& out = s.intersections[e * kIntersectionsPerEdge + k];
            out.face = faces[k];
            out.gradient = contour_gradient(s, particles, static_cast<int32_t>(e), n);
        }
        s.intersection_counts[e] = static_cast<uint8_t>(count);
    }
}

bool mesh_indices_valid(const LodView& lod)
{
    for (int32_t t = 0; t < lod.mesh.elements.count; ++t) {
        for (int k = 0; k < 3; ++k) {
            const int32_t v = lod.mesh.elements[t].v[k];
            if (v < 0 || v >= lod.particle_count) {
                return false;
            }
        }
    }
    for (int32_t i = 0; i < lod.mesh.edges.count; ++i) {
        if (lod.mesh.edges[i] < 0 || lod.mesh.edges[i] >= lod.particle_count) {
            return false;
        }
    }
    return true;
}

// MAIN: for every vertex the sorted ids of the vertices within
// kDisableNeighborDistance edges (5.9 FTriangleMesh::GetNRing).
bool build_rings(SelfCollision& s)
{
    const Host host = s.host;
    const int32_t n = s.particle_count;
    int32_t* degree = host.alloc<int32_t>(static_cast<uint64_t>(n) + 1);
    int32_t* adjacency = host.alloc<int32_t>(static_cast<uint64_t>(s.edge_count) * 2 + 1);
    int32_t* stamp = host.alloc<int32_t>(static_cast<uint64_t>(n));
    int32_t* queue = host.alloc<int32_t>(static_cast<uint64_t>(n));
    bool ok = degree && adjacency && stamp && queue;
    if (ok) {
        for (int32_t i = 0; i <= n; ++i) {
            degree[i] = 0;
        }
        for (int32_t i = 0; i < s.edge_count * 2; ++i) {
            ++degree[s.lod.mesh.edges[i]];
        }
        int32_t sum = 0;
        for (int32_t i = 0; i < n; ++i) {
            sum += degree[i];
            degree[i] = sum;       // one past the end of vertex i's list
        }
        degree[n] = sum;
        for (int32_t e = s.edge_count - 1; e >= 0; --e) {
            const int32_t a = s.lod.mesh.edges[2 * e];
            const int32_t b = s.lod.mesh.edges[2 * e + 1];
            adjacency[--degree[a]] = b;
            adjacency[--degree[b]] = a;
        }
        // Pass 0 counts, pass 1 fills.
        for (int pass = 0; ok && pass < 2; ++pass) {
            for (int32_t i = 0; i < n; ++i) {
                stamp[i] = -1;
            }
            uint64_t total = 0;
            for (int32_t root = 0; root < n; ++root) {
                int32_t tail = 0;
                int32_t level_begin = 0;
                queue[tail++] = root;
                stamp[root] = root;
                for (int32_t depth = 0; depth < kDisableNeighborDistance; ++depth) {
                    const int32_t level_end = tail;
                    for (int32_t q = level_begin; q < level_end; ++q) {
                        const int32_t u = queue[q];
                        for (int32_t k = degree[u]; k < degree[u + 1]; ++k) {
                            const int32_t w = adjacency[k];
                            if (stamp[w] != root) {
                                stamp[w] = root;
                                queue[tail++] = w;
                            }
                        }
                    }
                    level_begin = level_end;
                }
                if (pass == 1) {
                    // queue[1..tail) sorted ascending (insertion sort; rings are small).
                    int32_t* out = s.ring + s.ring_offsets[root];
                    for (int32_t q = 1; q < tail; ++q) {
                        const int32_t value = queue[q];
                        int32_t at = q - 1;
                        while (at > 0 && out[at - 1] > value) {
                            out[at] = out[at - 1];
                            --at;
                        }
                        out[at] = value;
                    }
                } else {
                    s.ring_offsets[root] = static_cast<int32_t>(total);
                }
                total += static_cast<uint64_t>(tail - 1);
            }
            if (pass == 0) {
                ok = total < 0x7fffffffu;
                if (ok) {
                    s.ring_offsets[n] = static_cast<int32_t>(total);
                    s.ring = host.alloc<int32_t>(total + 1, AGES_MEM_STATE);
                    ok = s.ring != nullptr;
                }
            }
        }
    }
    host.free(degree);
    host.free(adjacency);
    host.free(stamp);
    host.free(queue);
    return ok;
}

void build_edge_faces(SelfCollision& s)
{
    const TriangleMeshView& mesh = s.lod.mesh;
    const bool have_csr = mesh.point_to_triangle_offsets.count >= s.particle_count + 1;
    for (int32_t e = 0; e < s.edge_count; ++e) {
        s.edge_faces[2 * e] = -1;
        s.edge_faces[2 * e + 1] = -1;
        if (!have_csr) {
            continue;
        }
        const int32_t a = mesh.edges[2 * e];
        const int32_t b = mesh.edges[2 * e + 1];
        int found = 0;
        for (int32_t k = mesh.point_to_triangle_offsets[a]; k < mesh.point_to_triangle_offsets[a + 1] && found < 2; ++k) {
            const int32_t t = mesh.point_to_triangle[k];
            if (t < 0 || t >= s.triangle_count) {
                continue;
            }
            const int32_t* v = mesh.elements[t].v;
            if (v[0] == b || v[1] == b || v[2] == b) {
                s.edge_faces[2 * e + found++] = t;
            }
        }
    }
}

template <class T>
bool allocate(const Host& host, T*& out, uint64_t count)
{
    out = host.alloc<T>(count ? count : 1, AGES_MEM_STATE);
    return out != nullptr;
}

uint32_t table_size_for(int32_t items)
{
    uint32_t size = 64;
    while (size < static_cast<uint32_t>(items) * 2u && size < (1u << 22)) {
        size *= 2;
    }
    return size;
}

bool allocate_grid(const Host& host, Grid& g, int32_t items)
{
    const uint32_t size = table_size_for(items);
    g.mask = size - 1;
    g.inv_cell = 1;
    return allocate(host, g.head, size) && allocate(host, g.next, static_cast<uint64_t>(items)) &&
           allocate(host, g.cells, static_cast<uint64_t>(items) * 3);
}

void free_grid(const Host& host, Grid& g)
{
    host.free(g.head);
    host.free(g.next);
    host.free(g.cells);
}

}  // namespace

SelfCollision* self_collision_create(const ages_host_api* api, const LodView& lod, const Real*, const Vec3& up,
                                     const SelfCollisionSettings& settings, bool& failed)
{
    failed = false;
    if ((!settings.use_self_collisions && !settings.use_self_collision_spheres) || lod.particle_count <= 0 || lod.mesh.elements.count <= 0 ||
        !mesh_indices_valid(lod)) {
        return nullptr;
    }
    const Host host(api);
    SelfCollision* s = host.create<SelfCollision>();
    if (!s) {
        failed = true;
        return nullptr;
    }
    __builtin_memset(static_cast<void*>(s), 0, sizeof *s);
    s->host = host;
    s->settings = settings;
    s->up = up;
    s->lod = lod;
    s->particle_count = lod.particle_count;
    s->triangle_count = lod.mesh.elements.count;
    s->edge_count = lod.mesh.edges.count / 2;

    const uint64_t np = static_cast<uint64_t>(s->particle_count);
    const uint64_t ne = static_cast<uint64_t>(s->edge_count);
    const bool ok = allocate_grid(host, s->triangles, s->triangle_count) &&
                    allocate_grid(host, s->points, s->particle_count) &&
                    allocate(host, s->ring_offsets, np + 1) && allocate(host, s->edge_faces, ne * 2) &&
                    allocate(host, s->contacts, np * kContactsPerVertex) && allocate(host, s->contact_counts, np) &&
                    allocate(host, s->partners, np * kSpherePartners) && allocate(host, s->partner_counts, np) &&
                    allocate(host, s->intersections, ne * kIntersectionsPerEdge) &&
                    allocate(host, s->intersection_counts, ne) &&
                    allocate(host, s->debug_ends, np * kContactsPerVertex * 2) && build_rings(*s);
    if (!ok) {
        self_collision_destroy(s);
        failed = true;
        return nullptr;
    }
    __builtin_memset(s->contact_counts, 0, np);
    __builtin_memset(s->partner_counts, 0, np);
    __builtin_memset(s->intersection_counts, 0, ne ? ne : 1);
    __builtin_memset(static_cast<void*>(s->debug_ends), 0, np * kContactsPerVertex * 2 * sizeof(Vec3));
    build_edge_faces(*s);
    return s;
}

void self_collision_destroy(SelfCollision* s)
{
    if (!s) {
        return;
    }
    const Host host = s->host;
    free_grid(host, s->triangles);
    free_grid(host, s->points);
    host.free(s->ring_offsets);
    host.free(s->ring);
    host.free(s->edge_faces);
    host.free(s->contacts);
    host.free(s->contact_counts);
    host.free(s->partners);
    host.free(s->partner_counts);
    host.free(s->intersections);
    host.free(s->intersection_counts);
    host.free(s->debug_ends);
    host.free(s);
}

void self_collision_set_settings(SelfCollision& self, const SelfCollisionSettings& settings) { self.settings = settings; }
SelfCollisionSettings self_collision_settings(const SelfCollision& self) { return self.settings; }
void self_collision_set_parallel(SelfCollision& self, const Parallel& par) { self.parallel = par; }
void self_collision_set_record_debug(SelfCollision& self, uint32_t record) { self.record_debug = record; }

void self_collision_debug_lines(const SelfCollision& self, const DebugLineSink& sink)
{
    if (!sink.line || !self.record_debug) {
        return;
    }
    for (int32_t i = 0; i < self.particle_count; ++i) {
        for (int32_t k = 0; k < self.contact_counts[i]; ++k) {
            const int32_t slot = i * kContactsPerVertex + k;
            sink.line(sink.user, self.debug_ends[2 * slot], self.debug_ends[2 * slot + 1],
                      AGES_CLOTH_DEBUG_SELF_COLLISION);
        }
    }
}

// 5.9 FPBDTriangleMeshCollisions::Init, then the Init of the spring and sphere
// constraints.
void self_collision_init(SelfCollision& self, const ParticlesRange& particles, const StepContext& ctx)
{
    if (!ctx.detect_self_collisions || particles.size < self.particle_count) {
        return;
    }
    const Tri* tris = self.lod.mesh.elements.data;
    const Real radius = self.settings.thickness * kExtraThickness * Real(2);

    // Largest half extent of any triangle, which sets the cell size.
    Real half_extent = 0;
    for (int32_t t = 0; t < self.triangle_count; ++t) {
        const Vec3 p0 = particles.x[tris[t].v[0]];
        const Vec3 p1 = particles.x[tris[t].v[1]];
        const Vec3 p2 = particles.x[tris[t].v[2]];
        const Vec3 extent = vmax(p0, vmax(p1, p2)) - vmin(p0, vmin(p1, p2));
        const Real largest = rmax(extent.x, rmax(extent.y, extent.z));
        if (rfinite(largest)) {
            half_extent = rmax(half_extent, largest * Real(0.5));
        }
    }
    self.half_extent = half_extent;
    // 5.9 cell size: RadiusToLodSizeMultiplier (2) * 2 * thickness.
    const Real cell = rmax(rmax(self.settings.thickness * Real(4), radius + half_extent), Real(1.e-2));
    self.triangles.inv_cell = Real(1) / cell;
    grid_clear(self.triangles);
    for (int32_t t = self.triangle_count - 1; t >= 0; --t) {
        const int32_t* v = tris[t].v;
        // A triangle of three kinematic particles takes no part.
        if (particles.inv_m[v[0]] == 0 && particles.inv_m[v[1]] == 0 && particles.inv_m[v[2]] == 0) {
            continue;
        }
        const Vec3 p0 = particles.x[v[0]];
        const Vec3 p1 = particles.x[v[1]];
        const Vec3 p2 = particles.x[v[2]];
        if (!vfinite(p0) || !vfinite(p1) || !vfinite(p2)) {
            continue;
        }
        grid_insert(self.triangles, t, (vmin(p0, vmin(p1, p2)) + vmax(p0, vmax(p1, p2))) * Real(0.5));
    }

    DetectJob job{&self, &particles};
    const uint32_t np = static_cast<uint32_t>(self.particle_count);
    if (self.settings.use_self_collisions) {
        parallel_chunks(self.parallel, np, kGrain, detect_proximities, &job);
    } else {
        __builtin_memset(self.contact_counts, 0, np);
    }

    if (self.settings.use_self_collision_spheres && self.settings.sphere_radius > 0) {
        self.points.inv_cell = Real(1) / rmax(self.settings.sphere_radius * Real(2), Real(1.e-2));
        grid_clear(self.points);
        const View<const int32_t>& subset = self.lod.self_collision_vertices;
        if (subset.count > 0) {
            // The cooked subset is ascending, so buckets stay in index order.
            for (int32_t k = subset.count - 1; k >= 0; --k) {
                const int32_t i = subset[k];
                if (i >= 0 && i < self.particle_count && vfinite(particles.x[i])) {
                    grid_insert(self.points, i, particles.x[i]);
                }
            }
        } else {
            for (int32_t i = self.particle_count - 1; i >= 0; --i) {
                if (vfinite(particles.x[i])) {
                    grid_insert(self.points, i, particles.x[i]);
                }
            }
        }
        parallel_chunks(self.parallel, np, kGrain, detect_spheres, &job);
        if (subset.count > 0) {
            // Vertices outside the subset start no pairs.
            int32_t k = 0;
            for (int32_t i = 0; i < self.particle_count; ++i) {
                if (k < subset.count && subset[k] == i) {
                    ++k;
                } else {
                    self.partner_counts[i] = 0;
                }
            }
        }
    } else {
        __builtin_memset(self.partner_counts, 0, np);
    }

    if (self.settings.use_self_collisions && self.settings.use_self_intersections && self.edge_count > 0) {
        parallel_chunks(self.parallel, static_cast<uint32_t>(self.edge_count), kGrain, detect_intersections, &job);
    } else if (self.edge_count > 0) {
        __builtin_memset(self.intersection_counts, 0, static_cast<size_t>(self.edge_count));
    }
}

// 5.9 FPBDCollisionSpringConstraintsBase::ApplyDynamicConstraints, then
// FPBDSelfCollisionSphereConstraintsBase::Apply. Sequential, as in 5.9.
void self_collision_apply(SelfCollision& self, ParticlesRange& particles, const StepContext&)
{
    if (particles.size < self.particle_count) {
        return;
    }
    const Tri* tris = self.lod.mesh.elements.data;
    PAndInvM* p = particles.p_inv_m;
    const Vec3* x = particles.x;
    const Real height = self.settings.thickness * Real(2);
    const Real friction = rclamp(self.settings.friction_coefficient, Real(0), Real(1));

    for (int32_t i = 0; i < self.particle_count; ++i) {
        for (int32_t k = 0; k < self.contact_counts[i]; ++k) {
            const Contact& contact = self.contacts[i * kContactsPerVertex + k];
            const int32_t i2 = tris[contact.tri].v[0];
            const int32_t i3 = tris[contact.tri].v[1];
            const int32_t i4 = tris[contact.tri].v[2];
            const Real b0 = contact.bary[0];
            const Real b1 = contact.bary[1];
            const Real b2 = contact.bary[2];
            const Real triangle_inv_m = p[i2].inv_m * b0 + p[i3].inv_m * b1 + p[i4].inv_m * b2;
            const Real combined = p[i].inv_m + triangle_inv_m;
            if (!(combined > Real(1.e-7))) {
                continue;
            }
            Vec3 normal;
            if (!face_normal(p[i2].p, p[i3].p, p[i4].p, normal)) {
                continue;
            }
            if (contact.flip) {
                normal = -normal;
            }
            const Vec3 on_triangle = p[i2].p * b0 + p[i3].p * b1 + p[i4].p * b2;
            const Real separation = Vec3::dot(p[i].p - on_triangle, normal);
            if (!(separation <= height)) {
                continue;
            }
            const Real depth = height - separation;
            Vec3 delta = normal * (kSelfStiffness * depth / combined);
            if (friction > 0) {
                const Vec3 on_triangle_x = x[i2] * b0 + x[i3] * b1 + x[i4] * b2;
                const Vec3 relative = (p[i].p - x[i]) - (on_triangle - on_triangle_x) +
                                      delta * (p[i].inv_m - triangle_inv_m);
                const Vec3 tangent = relative - normal * Vec3::dot(relative, normal);
                const Real length = rsqrt_of(tangent.size_squared());
                if (length >= kSmallNumber) {
                    const Real ratio = rmin(depth * friction, length) / length;
                    delta -= tangent * (ratio / combined);
                }
            }
            if (p[i].inv_m > 0) {
                p[i].p += delta * p[i].inv_m;
            }
            if (p[i2].inv_m > 0) {
                p[i2].p -= delta * (p[i2].inv_m * b0);
            }
            if (p[i3].inv_m > 0) {
                p[i3].p -= delta * (p[i3].inv_m * b1);
            }
            if (p[i4].inv_m > 0) {
                p[i4].p -= delta * (p[i4].inv_m * b2);
            }
        }
    }

    const Real diameter = self.settings.sphere_radius * Real(2);
    const Real diameter_sq = diameter * diameter;
    const Real stiffness = rclamp(self.settings.sphere_stiffness, Real(0), Real(1));
    if (!self.settings.use_self_collision_spheres || !(stiffness > 0)) {
        return;
    }
    for (int32_t i = 0; i < self.particle_count; ++i) {
        for (int32_t k = 0; k < self.partner_counts[i]; ++k) {
            const int32_t j = self.partners[i * kSpherePartners + k];
            const Real combined = p[i].inv_m + p[j].inv_m;
            const Vec3 difference = p[i].p - p[j].p;
            const Real dist_sq = difference.size_squared();
            if (!(combined >= Real(1.e-7)) || !(dist_sq < diameter_sq) || !(dist_sq > kSmallNumber)) {
                continue;
            }
            const Real dist = rsqrt_of(dist_sq);
            const Vec3 delta = difference * (stiffness * (dist - diameter) / (combined * dist));
            if (p[i].inv_m > 0) {
                p[i].p -= delta * p[i].inv_m;
            }
            if (p[j].inv_m > 0) {
                p[j].p += delta * p[j].inv_m;
            }
        }
    }
}

// 5.9 FPBDTriangleMeshIntersections::Apply.
void self_intersection_pre_substep(SelfCollision& self, ParticlesRange& particles, const StepContext&)
{
    if (!self.settings.use_self_collisions || !self.settings.use_self_intersections ||
        particles.size < self.particle_count) {
        return;
    }
    const Tri* tris = self.lod.mesh.elements.data;
    PAndInvM* p = particles.p_inv_m;
    for (int32_t e = 0; e < self.edge_count; ++e) {
        for (int32_t k = 0; k < self.intersection_counts[e]; ++k) {
            const Intersection& hit = self.intersections[e * kIntersectionsPerEdge + k];
            const Real length_sq = hit.gradient.size_squared();
            if (!(length_sq > 0) || !rfinite(length_sq)) {
                continue;
            }
            const Vec3 delta = hit.gradient * (kIntersectionMaxDelta / rsqrt_of(length_sq + kRegularizeEpsilonSq));
            for (int end = 0; end < 2; ++end) {
                const int32_t v = self.lod.mesh.edges[2 * e + end];
                if (p[v].inv_m > 0) {
                    p[v].p += delta;
                }
            }
            for (int corner = 0; corner < 3; ++corner) {
                const int32_t v = tris[hit.face].v[corner];
                if (p[v].inv_m > 0) {
                    p[v].p -= delta;
                }
            }
        }
    }
}

// 5.9 runs post-step contour minimisation only when NumContourMinimizationPostSteps
// is above zero. Its default is zero and ages_cloth_config has no field for it.
void self_intersection_post_substep(SelfCollision&, ParticlesRange&, const StepContext&) {}

}  // namespace cloth
}  // namespace ages
