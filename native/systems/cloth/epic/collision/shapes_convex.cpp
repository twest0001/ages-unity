// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Convex.h (PhiWithNormalInternal),
//   Plane.h (FindClosestPointOnTriangle)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: face vertex lists are built from the planes and surface points (the ABI
// carries no face indices). Outside the hull 5.9 measures to the faces of the single
// plane with the largest signed distance; here every face whose plane separates the
// point is measured, which gives the exact distance near edges and corners too.
// Without surface points the largest plane distance is returned.
#include "shapes.hpp"

#include "collision_math.hpp"

namespace ages {
namespace cloth {

namespace {

inline Vec3 plane_normal(const Real* planes, int32_t i)
{
    return Vec3(planes[4 * i], planes[4 * i + 1], planes[4 * i + 2]);
}

inline Real plane_signed_distance(const Real* planes, int32_t i, const Vec3& p)
{
    return Vec3::dot(plane_normal(planes, i), p) - planes[4 * i + 3];
}

// A monotonic stand-in for atan2 over a full turn, in [0, 4): ordering only.
inline Real diamond_angle(Real y, Real x)
{
    const Real d = rabs(x) + rabs(y);
    if (d <= 0) {
        return 0;
    }
    const Real t = y / d;
    if (x >= 0) {
        return y >= 0 ? t : Real(4) + t;
    }
    return Real(2) - t;
}

}  // namespace

int32_t convex_build_faces(const Real* planes, int32_t plane_count, const Vec3* points, int32_t point_count,
                           Vec3* out_table, int32_t capacity)
{
    if (plane_count <= 0 || plane_count > kMaxShapePlanes || point_count <= 0 || point_count > kMaxShapePoints ||
        capacity < plane_count) {
        return -1;
    }
    Real extent = 0;
    for (int32_t i = 1; i < point_count; ++i) {
        extent = rmax(extent, (points[i] - points[0]).size_squared());
    }
    const Real tolerance = Real(1.e-3) + Real(1.e-5) * rsqrt_of(extent);

    int32_t used = plane_count;
    for (int32_t f = 0; f < plane_count; ++f) {
        int32_t index[kMaxShapePoints];
        Real angle[kMaxShapePoints];
        int32_t n = 0;
        Vec3 centroid(0);
        for (int32_t i = 0; i < point_count; ++i) {
            if (rabs(plane_signed_distance(planes, f, points[i])) <= tolerance) {
                index[n++] = i;
                centroid += points[i];
            }
        }
        if (n >= 3) {
            centroid = centroid / Real(n);
            const Vec3 normal = plane_normal(planes, f).get_safe_normal();
            Vec3 u = points[index[0]] - centroid;
            u = (u - normal * Vec3::dot(u, normal)).get_safe_normal();
            const Vec3 v = Vec3::cross(normal, u);
            for (int32_t i = 0; i < n; ++i) {
                const Vec3 d = points[index[i]] - centroid;
                angle[i] = diamond_angle(Vec3::dot(d, v), Vec3::dot(d, u));
            }
            // Insertion sort by (angle, index): faces are small.
            for (int32_t i = 1; i < n; ++i) {
                const Real a = angle[i];
                const int32_t id = index[i];
                int32_t j = i - 1;
                while (j >= 0 && (angle[j] > a || (angle[j] == a && index[j] > id))) {
                    angle[j + 1] = angle[j];
                    index[j + 1] = index[j];
                    --j;
                }
                angle[j + 1] = a;
                index[j + 1] = id;
            }
        } else {
            n = 0;
        }
        if (n > capacity - used) {
            return -1;
        }
        out_table[f] = Vec3(Real(point_count + used), Real(n), 0);
        for (int32_t i = 0; i < n; ++i) {
            out_table[used + i] = points[index[i]];
        }
        used += n;
    }
    return used;
}

Real convex_phi_with_normal(const Shape& shape, const ShapePools& pools, const Vec3& x, Vec3& out_normal)
{
    const Real* planes = pools.planes + 4 * shape.first_plane;
    const int32_t plane_count = shape.plane_count;
    if (plane_count <= 0) {
        out_normal = Vec3(1, 0, 0);   // AGES-AXIS-OK: collider frame
        return kBigReal;
    }
    Real max_phi = -kBigReal;
    int32_t max_plane = 0;
    for (int32_t i = 0; i < plane_count; ++i) {
        const Real phi = plane_signed_distance(planes, i, x);
        if (phi > max_phi) {
            max_phi = phi;
            max_plane = i;
        }
    }
    out_normal = plane_normal(planes, max_plane);
    if (max_phi <= 0 || shape.point_count <= 0) {
        return max_phi;
    }

    const Vec3* table = pools.points + shape.first_point + shape.point_count;
    Real best = kBigReal;
    Vec3 best_point(0);
    for (int32_t f = 0; f < plane_count; ++f) {
        const Real phi = plane_signed_distance(planes, f, x);
        const int32_t count = static_cast<int32_t>(table[f].y);
        if (phi <= 0 || count < 3) {
            continue;
        }
        const Vec3* face = pools.points + shape.first_point + static_cast<int32_t>(table[f].x);
        const Vec3 on_plane = x - plane_normal(planes, f) * phi;
        for (int32_t k = 0; k < count - 2; ++k) {
            const Vec3 p = closest_point_on_triangle(on_plane, face[0], face[k + 1], face[k + 2], x);
            const Real d = (p - x).size_squared();
            if (d < best) {
                best = d;
                best_point = p;
            }
        }
    }
    if (best >= kBigReal) {
        return max_phi;
    }
    const Vec3 difference = x - best_point;
    const Real phi = difference.size();
    if (phi > kSmallNumber) {
        out_normal = difference / phi;
    }
    return phi;
}

AABB3 convex_bounds(const Shape& shape, const ShapePools& pools)
{
    AABB3 box = AABB3::empty_aabb();
    if (shape.point_count > 0) {
        for (int32_t i = 0; i < shape.point_count; ++i) {
            box.grow_to_include(pools.points[shape.first_point + i]);
        }
        return box;
    }
    // Planes only: the hull vertices are the plane triple intersections inside every plane.
    const Real* planes = pools.planes + 4 * shape.first_plane;
    const int32_t n = shape.plane_count;
    for (int32_t i = 0; i < n; ++i) {
        for (int32_t j = i + 1; j < n; ++j) {
            const Vec3 nij = Vec3::cross(plane_normal(planes, i), plane_normal(planes, j));
            for (int32_t k = j + 1; k < n; ++k) {
                const Vec3 nk = plane_normal(planes, k);
                const Real det = Vec3::dot(nij, nk);
                if (rabs(det) < Real(1.e-6)) {
                    continue;
                }
                const Vec3 p = (Vec3::cross(plane_normal(planes, j), nk) * planes[4 * i + 3] +
                                Vec3::cross(nk, plane_normal(planes, i)) * planes[4 * j + 3] + nij * planes[4 * k + 3]) /
                               det;
                bool inside = true;
                for (int32_t m = 0; m < n && inside; ++m) {
                    inside = plane_signed_distance(planes, m, p) <= Real(1.e-2);
                }
                if (inside) {
                    box.grow_to_include(p);
                }
            }
        }
    }
    return box;
}

}  // namespace cloth
}  // namespace ages
