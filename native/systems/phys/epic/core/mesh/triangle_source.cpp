// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/TriangleMeshImplicitObject.h, HeightField.h,
//           Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/TriangleMeshImplicitObject.cpp,
//           HeightField.cpp (BVH traversal, grid walk, cell triangulation)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: a binary BVH walk for meshes and a quadtree walk over the height mips.
// Instance scale is applied here; a mirroring scale swaps the winding back.

#include "triangle_source.hpp"

#include "../heightfield/heightfield_data.hpp"
#include "systems/phys/common/dmath64.hpp"
#include "../cook/cook.hpp"
#include "../queries/primitives.hpp"
#include "mesh_data.hpp"

namespace ages {
namespace phys {
namespace core {
namespace {

constexpr int32_t kStack = 128;
constexpr Real kDegenerateArea2 = Real(1e-12);
constexpr Real kConvexTolerance = Real(1e-3);   // cm

Real reciprocal(Real s) { return dm::abs(s) > Real(1e-12) ? 1 / s : Real(0); }

// The box that scaling by s maps onto b.
AABB3 unscale(const AABB3& b, const Vec3& s)
{
    const Vec3 inv(reciprocal(s.x), reciprocal(s.y), reciprocal(s.z));
    AABB3 out = AABB3::empty_aabb();
    out.grow_to_include(b.min * inv);
    out.grow_to_include(b.max * inv);
    return out;
}

bool mirrored(const Vec3& s) { return s.x * s.y * s.z < 0; }

// Corners of a triangle, scaled, in front-facing order. False for holes and slivers.
bool mesh_corners(const MeshData& m, const Vec3& scale, int32_t face, Vec3 v[3])
{
    if (face < 0 || uint32_t(face) >= m.triangle_count) return false;
    for (uint32_t k = 0; k < 3; ++k) v[k] = Vec3(m.vertices()[m.index(uint32_t(face) * 3 + k)]) * scale;
    if (mirrored(scale)) {
        const Vec3 t = v[1];
        v[1] = v[2];
        v[2] = t;
    }
    return Vec3::cross(v[1] - v[0], v[2] - v[0]).size_squared() > kDegenerateArea2;
}

bool field_corners(const HeightFieldData& h, const Vec3& scale, int32_t face, Vec3 v[3])
{
    const uint32_t cx = h.cols - 1, cy = h.rows - 1;
    if (face < 0 || uint32_t(face) >= cx * cy * 2) return false;
    const uint32_t cell = uint32_t(face) / 2;
    if (h.materials() && h.materials()[cell] == kHeightFieldHole) return false;
    const uint32_t x = cell % cx, y = cell / cx;
    const uint32_t second = uint32_t(face) & 1;
    // Split along the (x, y) - (x+1, y+1) diagonal; both halves wind about +Z.
    const uint32_t px[3] = {x, x + 1, second ? x : x + 1};
    const uint32_t py[3] = {y, second ? y + 1 : y, y + 1};
    for (int32_t k = 0; k < 3; ++k) {
        const Vec3 grid(Real(px[k]) * h.col_spacing, Real(py[k]) * h.row_spacing, h.height(px[k], py[k]));
        v[k] = h.to_local(grid) * scale;
    }
    if (mirrored(scale)) {
        const Vec3 t = v[1];
        v[1] = v[2];
        v[2] = t;
    }
    return Vec3::cross(v[1] - v[0], v[2] - v[0]).size_squared() > kDegenerateArea2;
}

// The face across edge e (0..2) of the unswapped triangle, or -1.
int32_t field_neighbour(const HeightFieldData& h, int32_t face, int32_t e)
{
    const int32_t cx = int32_t(h.cols - 1), cy = int32_t(h.rows - 1);
    const int32_t cell = face / 2;
    const int32_t x = cell % cx, y = cell / cx;
    if ((face & 1) == 0) {
        if (e == 0) return y > 0 ? (cell - cx) * 2 + 1 : -1;
        if (e == 1) return x + 1 < cx ? (cell + 1) * 2 + 1 : -1;
        return face + 1;
    }
    if (e == 0) return face - 1;
    if (e == 1) return y + 1 < cy ? (cell + cx) * 2 : -1;
    return x > 0 ? (cell - 1) * 2 : -1;
}

bool corners(const TriangleSource& s, int32_t face, Vec3 v[3])
{
    if (s.geom->type == GeomType::TriangleMesh) return mesh_corners(*s.geom->mesh(), s.scale, face, v);
    return field_corners(*s.geom->height_field(), s.scale, face, v);
}

AABB3 triangle_bounds(const Vec3 v[3])
{
    AABB3 b = AABB3::empty_aabb();
    for (int32_t k = 0; k < 3; ++k) b.grow_to_include(v[k]);
    return b;
}

struct Node {
    uint32_t level, x, y;
};

// Grid-space bounds of a quadtree node.
AABB3 field_node_bounds(const HeightFieldData& h, const Node& n)
{
    const uint32_t cx = h.cols - 1, cy = h.rows - 1;
    const uint32_t x0 = n.x << n.level, y0 = n.y << n.level;
    uint32_t x1 = (n.x + 1) << n.level, y1 = (n.y + 1) << n.level;
    if (x1 > cx) x1 = cx;
    if (y1 > cy) y1 = cy;
    Real lo, hi;
    if (n.level == 0) {
        const Real a = h.height(x0, y0), b = h.height(x0 + 1, y0), c = h.height(x0, y0 + 1), d = h.height(x0 + 1, y0 + 1);
        lo = a < b ? a : b;
        lo = lo < c ? lo : c;
        lo = lo < d ? lo : d;
        hi = a > b ? a : b;
        hi = hi > c ? hi : c;
        hi = hi > d ? hi : d;
    } else {
        const HeightRange r = h.level(n.level)[n.y * HeightFieldData::blocks(cx, n.level) + n.x];
        lo = h.height_min + h.height_scale * r.min;
        hi = h.height_min + h.height_scale * r.max;
    }
    return AABB3{Vec3(Real(x0) * h.col_spacing, Real(y0) * h.row_spacing, lo),
                 Vec3(Real(x1) * h.col_spacing, Real(y1) * h.row_spacing, hi)};
}

// Walk the quadtree; test() returns the entry order key of a node or false to skip.
template <class Test, class Cell>
void walk_field(const HeightFieldData& h, Test test, Cell cell)
{
    const uint32_t cx = h.cols - 1, cy = h.rows - 1;
    Node stack[kStack];
    int32_t n = 0;
    stack[n++] = Node{h.level_count, 0, 0};
    while (n > 0) {
        const Node node = stack[--n];
        Real key;
        if (!test(field_node_bounds(h, node), key)) continue;
        if (node.level == 0) {
            if (!cell(node.y * cx + node.x)) return;
            continue;
        }
        const uint32_t l = node.level - 1;
        const uint32_t bx = HeightFieldData::blocks(cx, l), by = HeightFieldData::blocks(cy, l);
        Node child[4];
        Real keys[4];
        int32_t m = 0;
        for (uint32_t k = 0; k < 4; ++k) {
            const Node c = {l, node.x * 2 + (k & 1), node.y * 2 + (k >> 1)};
            if (c.x >= bx || c.y >= by) continue;
            Real ck;
            if (!test(field_node_bounds(h, c), ck)) continue;
            // Insert by descending key so the nearest child is popped first.
            int32_t at = m++;
            while (at > 0 && keys[at - 1] < ck) {
                keys[at] = keys[at - 1];
                child[at] = child[at - 1];
                --at;
            }
            keys[at] = ck;
            child[at] = c;
        }
        for (int32_t i = 0; i < m && n < kStack; ++i) stack[n++] = child[i];
    }
}

}  // namespace

bool make_triangle_source(const GeomRef& g, TriangleSource& out)
{
    if (!is_triangle_geom(g.type) || !g.data) return false;
    out.geom = &g;
    out.scale = (g.flags & kGeomFlagScaled) ? g.scale : Vec3(1, 1, 1);
    return true;
}

AABB3 TriangleSource::bounds() const
{
    const AABB3 b = geom->type == GeomType::TriangleMesh ? geom->mesh()->bounds : geom->height_field()->bounds;
    AABB3 out = AABB3::empty_aabb();
    out.grow_to_include(b.min * scale);
    out.grow_to_include(b.max * scale);
    return out;
}

bool TriangleSource::triangle(int32_t face, Triangle& out) const
{
    if (!corners(*this, face, out.v)) return false;
    out.face_index = face;
    out.has_neighbour = 0;
    out.convex_edges = 0;
    const Vec3 n = Vec3::cross(out.v[1] - out.v[0], out.v[2] - out.v[0]).get_safe_normal(0);
    const bool swapped = mirrored(scale);
    for (int32_t e = 0; e < 3; ++e) {
        // Swapping two corners reverses the edge order: 0 <-> 2.
        const int32_t stored = swapped ? 2 - e : e;
        const int32_t other = geom->type == GeomType::TriangleMesh
                                  ? geom->mesh()->adjacency()[face * 3 + stored]
                                  : field_neighbour(*geom->height_field(), face, stored);
        Vec3 u[3];
        out.neighbour_normal[e] = n;
        if (other < 0 || !corners(*this, other, u)) continue;
        out.has_neighbour |= uint8_t(1u << e);
        out.neighbour_normal[e] = Vec3::cross(u[1] - u[0], u[2] - u[0]).get_safe_normal(0);
        Real below = 0;
        for (int32_t k = 0; k < 3; ++k) {
            const Real d = Vec3::dot(n, u[k] - out.v[0]);
            if (d < below) below = d;
        }
        if (below < -kConvexTolerance) out.convex_edges |= uint8_t(1u << e);
    }
    return true;
}

void TriangleSource::overlap(const AABB3& box, void* user, TriangleVisit visit) const
{
    const AABB3 local = unscale(box, scale);
    if (geom->type == GeomType::TriangleMesh) {
        const MeshData& m = *geom->mesh();
        uint32_t stack[kStack];
        int32_t n = 0;
        stack[n++] = 0;
        while (n > 0) {
            const MeshNode& node = m.nodes()[stack[--n]];
            if (!local.intersects(AABB3{Vec3(node.min), Vec3(node.max)})) continue;
            if (node.count == 0) {
                if (n + 2 <= kStack) {
                    stack[n++] = node.first + 1;
                    stack[n++] = node.first;
                }
                continue;
            }
            for (uint32_t i = node.first; i < node.first + node.count; ++i) {
                const int32_t face = int32_t(m.leaf_triangles()[i]);
                Vec3 v[3];
                if (!mesh_corners(m, scale, face, v) || !box.intersects(triangle_bounds(v))) continue;
                if (!visit(user, face)) return;
            }
        }
        return;
    }
    const HeightFieldData& h = *geom->height_field();
    AABB3 grid = AABB3::empty_aabb();
    grid.grow_to_include(h.to_grid(local.min));
    grid.grow_to_include(h.to_grid(local.max));
    walk_field(
        h,
        [&](const AABB3& b, Real& key) {
            key = 0;
            return grid.intersects(b);
        },
        [&](uint32_t cell) {
            for (int32_t t = 0; t < 2; ++t) {
                const int32_t face = int32_t(cell) * 2 + t;
                Vec3 v[3];
                if (!field_corners(h, scale, face, v) || !box.intersects(triangle_bounds(v))) continue;
                if (!visit(user, face)) return false;
            }
            return true;
        });
}

void TriangleSource::raycast(const Vec3& start, const Vec3& dir, Real length, const Vec3& half_extents, void* user,
                             TriangleRayVisit visit) const
{
    // Work unscaled: the ray parameter is the same on both sides of a scale.
    const Vec3 inv(reciprocal(scale.x), reciprocal(scale.y), reciprocal(scale.z));
    const Vec3 s = start * inv, d = dir * inv;
    Vec3 half(dm::abs(half_extents.x * inv.x), dm::abs(half_extents.y * inv.y), dm::abs(half_extents.z * inv.z));
    half += Vec3(Real(1e-6), Real(1e-6), Real(1e-6));
    Real limit = length;

    if (geom->type == GeomType::TriangleMesh) {
        const MeshData& m = *geom->mesh();
        const auto enter = [&](uint32_t index, Real& t) {
            const MeshNode& node = m.nodes()[index];
            Vec3 normal;
            return ray_box(Vec3(node.min) - half, Vec3(node.max) + half, s, d, limit, t, normal);
        };
        uint32_t stack[kStack];
        int32_t n = 0;
        stack[n++] = 0;
        while (n > 0) {
            const uint32_t index = stack[--n];
            Real t;
            if (!enter(index, t)) continue;
            const MeshNode& node = m.nodes()[index];
            if (node.count == 0) {
                if (n + 2 > kStack) continue;
                Real ta = 0, tb = 0;
                const bool a = enter(node.first, ta), b = enter(node.first + 1, tb);
                const bool a_first = !b || (a && ta <= tb);
                if (a_first) {
                    if (b) stack[n++] = node.first + 1;
                    if (a) stack[n++] = node.first;
                } else {
                    if (a) stack[n++] = node.first;
                    stack[n++] = node.first + 1;
                }
                continue;
            }
            for (uint32_t i = node.first; i < node.first + node.count; ++i) {
                if (!visit(user, int32_t(m.leaf_triangles()[i]), &limit)) return;
            }
        }
        return;
    }
    const HeightFieldData& h = *geom->height_field();
    const Vec3 gs = h.to_grid(s);
    const Vec3 gd(Vec3::dot(d, h.axis_x), Vec3::dot(d, h.axis_y), Vec3::dot(d, h.axis_z));
    const Vec3 gh(dm::abs(Vec3::dot(half, h.axis_x)), dm::abs(Vec3::dot(half, h.axis_y)),
                  dm::abs(Vec3::dot(half, h.axis_z)));
    walk_field(
        h,
        [&](const AABB3& b, Real& key) {
            Vec3 normal;
            return ray_box(b.min - gh, b.max + gh, gs, gd, limit, key, normal);
        },
        [&](uint32_t cell) {
            for (int32_t t = 0; t < 2; ++t) {
                if (!visit(user, int32_t(cell) * 2 + t, &limit)) return false;
            }
            return true;
        });
}

}  // namespace core

int32_t geom_face_material_index(const GeomRef& g, int32_t face_index)
{
    if (!g.data || face_index < 0) return -1;
    if (g.type == GeomType::TriangleMesh) {
        const MeshData& m = *g.mesh();
        if (uint32_t(face_index) >= m.triangle_count || !m.materials()) return -1;
        return int32_t(m.materials()[face_index]);
    }
    if (g.type == GeomType::HeightField) {
        const HeightFieldData& h = *g.height_field();
        const uint32_t cell = uint32_t(face_index) / 2;
        if (cell >= (h.cols - 1) * (h.rows - 1) || !h.materials()) return -1;
        return int32_t(h.materials()[cell]);
    }
    return -1;
}

}  // namespace phys
}  // namespace ages
