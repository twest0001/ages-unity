// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Sphere.h, Capsule.h, TaperedCapsule.h,
//   TaperedCylinder.h, ImplicitObjectUnion.h, ChaosCore/Public/Chaos/AABB.h (PhiWithNormal, BoundingBox);
//   Engine/Plugins/ChaosCloth/Source/ChaosCloth/Private/ChaosCloth/ChaosClothingSimulationCollider.cpp (shape building)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: float throughout; virtual FImplicitObject hierarchy -> a tagged Shape and
// a switch. The convex shape lives in shapes_convex.cpp.
#include "shapes.hpp"

#include "collision_math.hpp"

namespace ages {
namespace cloth {

Real convex_phi_with_normal(const Shape& shape, const ShapePools& pools, const Vec3& x, Vec3& out_normal);
AABB3 convex_bounds(const Shape& shape, const ShapePools& pools);

namespace {

Shape make_shape(ShapeType type)
{
    Shape s{};
    s.type = type;
    return s;
}

// Axis and height of a segment shape, as the 5.9 constructors store them.
inline void segment_axis(const Shape& s, Vec3& axis, Real& height)
{
    const Vec3 d = s.p1 - s.p0;
    axis = d.get_safe_normal();
    height = d.size();
}

Real box_phi(const Shape& s, const Vec3& x, Vec3& normal)
{
    const Vec3 mn = s.p0 - s.half_extents;
    const Vec3 mx = s.p0 + s.half_extents;
    const Vec3 max_dists = x - mx;
    const Vec3 min_dists = mn - x;
    const bool inside = x.x <= mx.x && x.y <= mx.y && x.z <= mx.z && x.x >= mn.x && x.y >= mn.y && x.z >= mn.z;
    if (inside) {
        // 5.9 TVector::MaxAndAxis on the component-wise max (both are <= 0 inside).
        const Vec3 m(rmax(min_dists.x, max_dists.x), rmax(min_dists.y, max_dists.y), rmax(min_dists.z, max_dists.z));
        int axis;
        if (m.x > m.y) {
            axis = m.x > m.z ? 0 : 2;
        } else {
            axis = m.y > m.z ? 1 : 2;
        }
        normal = Vec3(0);
        normal[axis] = max_dists[axis] > min_dists[axis] ? Real(1) : Real(-1);
        return m[axis];
    }
    for (int i = 0; i < 3; ++i) {
        if (max_dists[i] > 0) {
            normal[i] = max_dists[i];
        } else if (min_dists[i] > 0) {
            normal[i] = -min_dists[i];
        } else {
            normal[i] = 0;
        }
    }
    const Real phi = safe_normalize_ue(normal);
    if (phi < kKindaSmallNumber) {
        for (int i = 0; i < 3; ++i) {
            if (normal[i] > 0) {
                normal[i] = 1;
            } else if (normal[i] < 0) {
                normal[i] = -1;
            }
        }
        normal = normal.get_safe_normal();
    }
    return phi;
}

Real tapered_cylinder_radius_at(const Shape& s, Real distance, Real height)
{
    const Real alpha = distance / height;
    return s.radius0 * (Real(1) - alpha) + s.radius1 * alpha;
}

Real tapered_cylinder_phi(const Shape& s, const Vec3& x, Vec3& normal)
{
    Vec3 axis;
    Real height;
    segment_axis(s, axis, height);
    const Vec3 normal1 = axis;
    const Vec3 normal2 = -normal1;
    const Real distance1 = Vec3::dot(x - s.p0, normal1);
    if (distance1 < kSmallNumber) {
        const Vec3 v = x - (normal1 * distance1 + s.p0);
        if (v.size() > s.radius0) {
            const Vec3 corner = v.get_safe_normal() * s.radius0 + s.p0;
            const Vec3 corner_vector = x - corner;
            normal = corner_vector.get_safe_normal();
            return corner_vector.size();
        }
        normal = -normal1;
        return -distance1;
    }
    const Real distance2 = height - distance1;
    if (distance2 < kSmallNumber) {
        const Vec3 v = x - (normal2 * distance2 + s.p1);
        if (v.size() > s.radius1) {
            const Vec3 corner = v.get_safe_normal() * s.radius1 + s.p1;
            const Vec3 corner_vector = x - corner;
            normal = corner_vector.get_safe_normal();
            return corner_vector.size();
        }
        normal = -normal2;
        return -distance2;
    }
    const Vec3 side_vector = x - (normal1 * distance1 + s.p0);
    const Real side_distance = side_vector.size() - tapered_cylinder_radius_at(s, distance1, height);
    if (side_distance < 0) {
        const Real top_distance = distance1 < distance2 ? distance1 : distance2;
        if (top_distance < -side_distance) {
            normal = distance1 < distance2 ? -normal1 : -normal2;
            return -top_distance;
        }
    }
    normal = side_vector.get_safe_normal();
    return side_distance;
}

}  // namespace

Shape make_sphere(const Vec3& center, Real radius)
{
    Shape s = make_shape(ShapeType::Sphere);
    s.p0 = center;
    s.p1 = center;
    s.radius0 = radius;
    s.radius1 = radius;
    return s;
}

Shape make_capsule(const Vec3& p0, const Vec3& p1, Real radius)
{
    Shape s = make_shape(ShapeType::Capsule);
    s.p0 = p0;
    s.p1 = p1;
    s.radius0 = radius;
    s.radius1 = radius;
    return s;
}

Shape make_tapered_capsule(const Vec3& p0, const Vec3& p1, Real radius0, Real radius1, const Vec3& one_sided_normal)
{
    Shape s = make_shape(ShapeType::TaperedCapsule);
    s.p0 = p0;
    s.p1 = p1;
    s.radius0 = radius0;
    s.radius1 = radius1;
    // 5.9: the split normal is made perpendicular to the axis.
    const Vec3 axis = (p1 - p0).get_safe_normal();
    s.one_sided_normal = (one_sided_normal - axis * Vec3::dot(one_sided_normal, axis)).get_safe_normal();
    const Vec3& n = s.one_sided_normal;
    s.one_sided = (rabs(n.x) > kKindaSmallNumber || rabs(n.y) > kKindaSmallNumber || rabs(n.z) > kKindaSmallNumber) ? 1 : 0;
    return s;
}

Shape make_tapered_cylinder(const Vec3& p0, const Vec3& p1, Real radius0, Real radius1)
{
    Shape s = make_shape(ShapeType::TaperedCylinder);
    s.p0 = p0;
    s.p1 = p1;
    s.radius0 = radius0;
    s.radius1 = radius1;
    return s;
}

Shape make_box(const Vec3& center, const Vec3& half_extents)
{
    Shape s = make_shape(ShapeType::Box);
    s.p0 = center;
    s.half_extents = half_extents;
    return s;
}

Shape make_union(int32_t first_child, int32_t child_count)
{
    Shape s = make_shape(ShapeType::Union);
    s.first_child = first_child;
    s.child_count = static_cast<uint16_t>(child_count);
    return s;
}

Shape make_sphere_connection(const Vec3& p0, const Vec3& p1, Real radius0, Real radius1, const Vec3& one_sided_normal)
{
    const Vec3 center = (p0 + p1) * Real(0.5);
    const Vec3 axis = (p1 - p0) * Real(0.5);
    const Vec3 a = center - axis;
    const Vec3 b = center + axis;
    const Real min_radius = rmin(radius0, radius1);
    const Real max_radius = rmax(radius0, radius1);
    const bool no_split = rabs(one_sided_normal.x) <= kKindaSmallNumber && rabs(one_sided_normal.y) <= kKindaSmallNumber &&
                          rabs(one_sided_normal.z) <= kKindaSmallNumber;
    if (axis.size_squared() < kSmallNumber && no_split) {
        return make_sphere(center, max_radius);
    }
    if (max_radius - min_radius < kKindaSmallNumber && no_split) {
        return make_capsule(a, b, max_radius);
    }
    return make_tapered_capsule(a, b, radius0, radius1, one_sided_normal);
}

Real phi_with_normal(const Shape& shape, const ShapePools& pools, const Vec3& local_point, Vec3& out_normal)
{
    const Vec3& x = local_point;
    switch (shape.type) {
    case ShapeType::Sphere:
        out_normal = x - shape.p0;
        return safe_normalize_ue(out_normal) - shape.radius0;
    case ShapeType::Capsule:
    case ShapeType::TaperedCapsule: {
        Vec3 axis;
        Real height;
        segment_axis(shape, axis, height);
        const Real along = rclamp(Vec3::dot(x - shape.p0, axis), 0, height);
        const Vec3 closest = shape.p0 + axis * along;
        Real radius = shape.radius0;
        if (shape.type == ShapeType::TaperedCapsule) {
            radius = height > kSmallNumber ? shape.radius0 + (shape.radius1 - shape.radius0) * (along / height)
                                           : rmax(shape.radius0, shape.radius1);
        }
        out_normal = x - closest;
        return safe_normalize_ue(out_normal) - radius;
    }
    case ShapeType::TaperedCylinder:
        return tapered_cylinder_phi(shape, x, out_normal);
    case ShapeType::Box:
        return box_phi(shape, x, out_normal);
    case ShapeType::Convex:
        return convex_phi_with_normal(shape, pools, x, out_normal);
    case ShapeType::Union: {
        Real phi = kBigReal;
        Vec3 normal(0);
        bool needs_normalize = false;
        for (int32_t i = 0; i < static_cast<int32_t>(shape.child_count); ++i) {
            Vec3 next_normal;
            const Real next = phi_with_normal(pools.shapes[shape.first_child + i], pools, x, next_normal);
            if (next < phi) {
                phi = next;
                normal = next_normal;
                needs_normalize = false;
            } else if (next == phi) {
                normal += next_normal;
                needs_normalize = true;
            }
        }
        if (needs_normalize) {
            normal = normal.get_safe_normal();
        }
        out_normal = normal;
        return phi;
    }
    }
    out_normal = Vec3(1, 0, 0);   // AGES-AXIS-OK: collider frame
    return kBigReal;
}

AABB3 shape_bounds(const Shape& shape, const ShapePools& pools)
{
    AABB3 box;
    switch (shape.type) {
    case ShapeType::Sphere:
    case ShapeType::Capsule:
    case ShapeType::TaperedCapsule:
    case ShapeType::TaperedCylinder: {
        const Real r = rmax(shape.radius0, shape.radius1);
        const Vec3 mn(rmin(shape.p0.x, shape.p1.x), rmin(shape.p0.y, shape.p1.y), rmin(shape.p0.z, shape.p1.z));
        const Vec3 mx(rmax(shape.p0.x, shape.p1.x), rmax(shape.p0.y, shape.p1.y), rmax(shape.p0.z, shape.p1.z));
        box.min = mn - Vec3(r);
        box.max = mx + Vec3(r);
        return box;
    }
    case ShapeType::Box:
        box.min = shape.p0 - shape.half_extents;
        box.max = shape.p0 + shape.half_extents;
        return box;
    case ShapeType::Convex:
        return convex_bounds(shape, pools);
    case ShapeType::Union: {
        box = AABB3::empty_aabb();
        for (int32_t i = 0; i < static_cast<int32_t>(shape.child_count); ++i) {
            box.grow_to_include(shape_bounds(pools.shapes[shape.first_child + i], pools));
        }
        return box;
    }
    }
    return AABB3::empty_aabb();
}

}  // namespace cloth
}  // namespace ages
