// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/ImplicitObject.h, Sphere.h, Box.h,
//           Capsule.h, ImplicitObjectScaled.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: the implicit-object virtuals as switches on GeomRef.

#include "../convex/convex_data.hpp"
#include "../gjk/support.hpp"
#include "systems/phys/common/dmath64.hpp"
#include "../mesh/triangle_source.hpp"
#include "mass.hpp"

namespace ages {
namespace phys {

AABB3 geom_bounds(const GeomRef& g)
{
    AABB3 out = AABB3::empty_aabb();
    switch (g.type) {
    case GeomType::Sphere:
        out.grow_to_include(g.p0);
        out.thicken(g.radius);
        break;
    case GeomType::Capsule:
        out.grow_to_include(g.p0);
        out.grow_to_include(g.p1);
        out.thicken(g.radius);
        break;
    case GeomType::Box:
        out = AABB3{g.p0, g.p1};
        out.thicken(g.margin);
        break;
    case GeomType::Convex:
    case GeomType::TriangleMesh:
    case GeomType::HeightField: {
        AABB3 local;
        if (g.type == GeomType::Convex) {
            if (!g.data) return out;
            local = g.convex()->bounds;
        } else {
            core::TriangleSource source;
            if (!core::make_triangle_source(g, source)) return out;
            return source.bounds();
        }
        const Vec3 s = (g.flags & kGeomFlagScaled) ? g.scale : Vec3(1, 1, 1);
        out.grow_to_include(local.min * s);
        out.grow_to_include(local.max * s);
        break;
    }
    }
    return out;
}

AABB3 geom_world_bounds(const GeomRef& g, const RigidTransform3& tm)
{
    // Spheres and capsules are exact; other shapes rotate their local box.
    RigidTransform3 rigid = tm;
    rigid.scale = Vec3(1, 1, 1);
    if (g.type == GeomType::Sphere || g.type == GeomType::Capsule) {
        AABB3 out = AABB3::empty_aabb();
        out.grow_to_include(rigid.transform_position_no_scale(g.p0));
        if (g.type == GeomType::Capsule) out.grow_to_include(rigid.transform_position_no_scale(g.p1));
        out.thicken(g.radius);
        return out;
    }
    return geom_bounds(g).transformed_aabb(rigid);
}

bool geom_mass_properties(const GeomRef& g, Real density, MassProperties& out)
{
    out = MassProperties();
    out.inertia_tensor_diagonal = Vec3();
    out.rotation_of_mass = Rotation3();
    out.center_of_mass = Vec3();
    out.volume = 0;
    out.mass = 0;
    switch (g.type) {
    case GeomType::Sphere: {
        const Real r = g.radius;
        out.volume = Real(4) / 3 * kPi * r * r * r;
        out.mass = out.volume * density;
        const Real i = Real(2) / 5 * out.mass * r * r;
        out.inertia_tensor_diagonal = Vec3(i, i, i);
        out.center_of_mass = g.p0;
        return true;
    }
    case GeomType::Box: {
        const Vec3 e = g.p1 - g.p0 + Vec3(g.margin, g.margin, g.margin) * Real(2);
        out.volume = e.x * e.y * e.z;
        out.mass = out.volume * density;
        const Real k = out.mass / 12;
        out.inertia_tensor_diagonal =
            Vec3(k * (e.y * e.y + e.z * e.z), k * (e.x * e.x + e.z * e.z), k * (e.x * e.x + e.y * e.y));
        out.center_of_mass = (g.p0 + g.p1) * Real(0.5);
        return true;
    }
    case GeomType::Capsule: {
        const Real r = g.radius;
        const Vec3 axis = g.p1 - g.p0;
        const Real h = axis.size();
        const Real cylinder = kPi * r * r * h;
        const Real sphere = Real(4) / 3 * kPi * r * r * r;
        out.volume = cylinder + sphere;
        out.mass = out.volume * density;
        const Real mc = cylinder * density, ms = sphere * density;
        const Real along = mc * r * r / 2 + ms * Real(2) / 5 * r * r;
        const Real across = mc * (h * h / 12 + r * r / 4) + ms * (Real(2) / 5 * r * r + h * h / 4 + Real(3) / 8 * h * r);
        out.inertia_tensor_diagonal = Vec3(across, across, along);
        out.center_of_mass = (g.p0 + g.p1) * Real(0.5);
        if (h > kSmallNumber) {
            const Vec3 z = axis / h;
            const Vec3 x = z.get_orthogonal_vector().get_safe_normal();
            out.rotation_of_mass = core::rotation_from_axes(x, Vec3::cross(z, x), z);
        }
        return true;
    }
    case GeomType::Convex: {
        if (!g.data) return false;
        const ConvexData& c = *g.convex();
        const Vec3 s = (g.flags & kGeomFlagScaled) ? g.scale : Vec3(1, 1, 1);
        const Real det = dm::abs(s.x * s.y * s.z);
        out.volume = c.volume * det;
        out.mass = out.volume * density;
        out.center_of_mass = c.center_of_mass * s;
        if (!(g.flags & kGeomFlagScaled)) {
            out.inertia_tensor_diagonal = c.inertia * density;
            out.rotation_of_mass = c.rotation_of_mass;
            return true;
        }
        // Scale the second moments: C = tr(I)/2 - I, C' = |det S| S C S.
        const core::Sym33 i = core::rotate_inertia(c.rotation_of_mass, c.inertia * density);
        const Real half = (i.xx + i.yy + i.zz) / 2;
        const Real cxx = (half - i.xx) * s.x * s.x * det;
        const Real cyy = (half - i.yy) * s.y * s.y * det;
        const Real czz = (half - i.zz) * s.z * s.z * det;
        core::Sym33 scaled;
        scaled.xx = cyy + czz;
        scaled.yy = cxx + czz;
        scaled.zz = cxx + cyy;
        scaled.xy = i.xy * s.x * s.y * det;
        scaled.xz = i.xz * s.x * s.z * det;
        scaled.yz = i.yz * s.y * s.z * det;
        core::diagonalize_inertia(scaled, out.inertia_tensor_diagonal, out.rotation_of_mass);
        return true;
    }
    case GeomType::TriangleMesh:
    case GeomType::HeightField:
        return false;
    }
    return false;
}

Vec3 geom_support(const GeomRef& g, const Vec3& dir, Real thickness, int32_t& in_out_vertex)
{
    core::SupportShape shape;
    if (!core::make_support_shape(g, shape)) return Vec3();
    return shape.support(dir, thickness, in_out_vertex);
}

}  // namespace phys
}  // namespace ages
