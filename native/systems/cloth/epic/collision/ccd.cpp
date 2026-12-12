// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/ImplicitObject.cpp (FindClosestIntersection,
//   FindClosestIntersectionImp), Public/Chaos/Sphere.h, Convex.h, ImplicitObjectUnion.h,
//   ChaosCore/Private/Chaos/AABB.cpp, ChaosCore/Public/Chaos/CorePlane.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: float; virtual dispatch -> switch; the sorted intersection lists of the
// box and convex become a single pass that keeps the nearest accepted point.
#include "shapes.hpp"

#include "collision_math.hpp"

namespace ages {
namespace cloth {

namespace {

constexpr Real kEpsilon = Real(1.e-4);
constexpr Real kStepSizeMultiplier = Real(0.5);   // ClosestIntersectionStepSizeMultiplier

// TCorePlane::FindClosestIntersection with thickness 0.
bool plane_intersection(const Vec3& plane_x, const Vec3& normal, const Vec3& start, const Vec3& end, Vec3& out)
{
    Vec3 direction = end - start;
    const Real length = direction.size();
    direction = direction.get_safe_normal();
    const Vec3 plane_to_start = plane_x - start;
    const Real denominator = Vec3::dot(direction, normal);
    if (denominator == 0) {
        if (Vec3::dot(plane_to_start, normal) == 0) {
            out = end;
            return true;
        }
        return false;
    }
    const Real root = Vec3::dot(plane_to_start, normal) / denominator;
    if (root < 0 || root > length) {
        return false;
    }
    out = direction * root + start;
    return true;
}

bool sphere_intersection(const Shape& s, const Vec3& start, const Vec3& end, Real thickness, Vec3& out)
{
    Vec3 direction = end - start;
    const Real length = direction.size();
    direction = direction.get_safe_normal();
    const Vec3 sphere_to_start = start - s.p0;
    const Real projected = Vec3::dot(direction, sphere_to_start);
    const Real radius = s.radius0 + thickness;
    const Real under_root = projected * projected - sphere_to_start.size_squared() + radius * radius;
    if (under_root < 0) {
        return false;
    }
    if (under_root == 0) {
        if (-projected < 0 || -projected > length) {
            return false;
        }
        out = direction * -projected + start;
        return true;
    }
    const Real root1 = -projected + rsqrt_of(under_root);
    const Real root2 = -projected - rsqrt_of(under_root);
    const bool in1 = !(root1 < 0 || root1 > length);
    const bool in2 = !(root2 < 0 || root2 > length);
    if (!in1 && !in2) {
        return false;
    }
    Real root;
    if (!in1) {
        root = root2;
    } else if (!in2) {
        root = root1;
    } else {
        root = root1 < root2 ? root1 : root2;
    }
    out = direction * root + start;
    return true;
}

// Keep the accepted intersection closest to the start.
struct Nearest {
    Real distance;
    bool found;
    Vec3 point;
    void add(const Vec3& p, const Vec3& start)
    {
        const Real d = (p - start).size_squared();
        if (!found || d < distance) {
            found = true;
            distance = d;
            point = p;
        }
    }
};

bool box_intersection(const Shape& s, const ShapePools& pools, const Vec3& start, const Vec3& end, Real thickness, Vec3& out)
{
    const Vec3 mn = s.p0 - s.half_extents - Vec3(thickness);
    const Vec3 mx = s.p0 + s.half_extents + Vec3(thickness);
    Nearest nearest{0, false, Vec3(0)};
    for (int i = 0; i < 3; ++i) {
        Vec3 axis(0);
        axis[i] = 1;
        for (int side = 0; side < 2; ++side) {
            Vec3 p;
            const bool hit = side == 0 ? plane_intersection(mn, -axis, start, end, p) : plane_intersection(mx, axis, start, end, p);
            if (!hit) {
                continue;
            }
            Vec3 normal;
            if (phi_with_normal(s, pools, p, normal) < thickness + kEpsilon) {
                nearest.add(p, start);
            }
        }
    }
    out = nearest.point;
    return nearest.found;
}

bool convex_intersection(const Shape& s, const ShapePools& pools, const Vec3& start, const Vec3& end, Real thickness, Vec3& out)
{
    const Real* planes = pools.planes + 4 * s.first_plane;
    Nearest nearest{0, false, Vec3(0)};
    for (int32_t i = 0; i < s.plane_count; ++i) {
        const Vec3 n(planes[4 * i], planes[4 * i + 1], planes[4 * i + 2]);
        const Real offset = thickness > 0 ? planes[4 * i + 3] + thickness : planes[4 * i + 3];
        Vec3 p;
        if (!plane_intersection(n * offset, n, start, end, p)) {
            continue;
        }
        Vec3 normal;
        if (phi_with_normal(s, pools, p, normal) < thickness + kEpsilon) {
            nearest.add(p, start);
        }
    }
    out = nearest.point;
    return nearest.found;
}

// FImplicitObject::FindClosestIntersectionImp: march along the ray by the phi value.
bool marching_intersection(const Shape& s, const ShapePools& pools, const Vec3& start, const Vec3& end, Real thickness,
                           Vec3& out)
{
    const Vec3 ray = end - start;
    const Real length = ray.size();
    const Vec3 direction = ray.get_unsafe_normal();
    Vec3 end_normal;
    const Real end_phi = phi_with_normal(s, pools, end, end_normal);
    Vec3 closest = start;
    Vec3 normal;
    Real phi = phi_with_normal(s, pools, closest, normal);
    // The 5.9 loop ends when phi stops decreasing or the ray is used up; the count
    // is a guard against a non-finite input.
    for (int step = 0; step < 1024 && phi > thickness + kEpsilon; ++step) {
        closest += direction * ((phi - thickness) * kStepSizeMultiplier);
        if ((closest - start).size() > length) {
            if (end_phi < thickness + kEpsilon) {
                out = end + end_normal * (-end_phi + thickness);
                return true;
            }
            return false;
        }
        if ((phi - thickness) < Real(1.e-2)) {
            closest += direction * Real(1.e-2);
            if ((closest - start).size() > length) {
                if (end_phi < thickness + kEpsilon) {
                    out = end + end_normal * (-end_phi + thickness);
                    return true;
                }
                return false;
            }
        }
        const Real new_phi = phi_with_normal(s, pools, closest, normal);
        if (new_phi >= phi) {
            if (end_phi < thickness + kEpsilon) {
                out = end + end_normal * (-end_phi + thickness);
                return true;
            }
            return false;
        }
        phi = new_phi;
    }
    if (phi < thickness + kEpsilon) {
        closest += normal * (-phi + thickness);
    }
    out = closest;
    return true;
}

bool intersection_imp(const Shape& s, const ShapePools& pools, const Vec3& start, const Vec3& end, Real thickness, Vec3& out)
{
    switch (s.type) {
    case ShapeType::Sphere:
        return sphere_intersection(s, start, end, thickness, out);
    case ShapeType::Box:
        return box_intersection(s, pools, start, end, thickness, out);
    case ShapeType::Convex:
        return convex_intersection(s, pools, start, end, thickness, out);
    case ShapeType::Union: {
        bool found = false;
        Real length = 0;
        for (int32_t i = 0; i < static_cast<int32_t>(s.child_count); ++i) {
            Vec3 p;
            if (!find_closest_intersection(pools.shapes[s.first_child + i], pools, start, end, thickness, p)) {
                continue;
            }
            const Real d = (p - start).size();
            if (!found || d < length) {
                found = true;
                length = d;
                out = p;
            }
        }
        return found;
    }
    case ShapeType::Capsule:
    case ShapeType::TaperedCapsule:
    case ShapeType::TaperedCylinder:
        return marching_intersection(s, pools, start, end, thickness, out);
    }
    return false;
}

}  // namespace

bool find_closest_intersection(const Shape& shape, const ShapePools& pools, const Vec3& start, const Vec3& end,
                               Real thickness, Vec3& out_point)
{
    // A start already on the thickened surface is a hit; an end in that fuzzy band
    // is pushed out of it so that an earlier hit is still found.
    Vec3 normal;
    const Real phi = phi_with_normal(shape, pools, start, normal);
    if (rabs(phi - thickness) <= kEpsilon) {
        out_point = start - normal * phi;
        return true;
    }
    Vec3 modified_end = end;
    const Vec3 start_to_end = end - start;
    const Real length_sq = start_to_end.size_squared();
    if (length_sq < kEpsilon * kEpsilon) {
        return false;
    }
    Vec3 end_normal;
    const Real end_phi = phi_with_normal(shape, pools, end, end_normal);
    if (rabs(end_phi - thickness) <= kEpsilon) {
        const Vec3 direction = start_to_end / rsqrt_of(length_sq);
        const Real d = Vec3::dot(direction, end_normal);
        if (rabs(d) <= kEpsilon) {
            out_point = end - normal * phi;
            return true;
        }
        modified_end = end + end_normal * (Real(2) * kEpsilon * (d > 0 ? Real(1) : Real(-1)));
    }
    return intersection_imp(shape, pools, start, modified_end, thickness, out_point);
}

}  // namespace cloth
}  // namespace ages
