// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Acceptance 1 for sphere, capsule, tapered capsule, box and union: phi against an
// independent distance on random points, and the normal by projecting back to the
// surface. Convex and tapered cylinder are not covered yet.
#include <math.h>
#include <string.h>

#include "ages/cloth/colliders.hpp"

#include "colliders_api.hpp"

#include "cloth_collision_common.hpp"

using namespace ages::cloth;

namespace {

struct D3 {
    double x, y, z;
};

D3 d3(const Vec3& v) { return D3{v.x, v.y, v.z}; }

// Distance to the axis point, with the 5.9 radius at that point.
double axis_distance(const Shape& s, const Vec3& q)
{
    const D3 a = d3(s.p0), b = d3(s.p1), p = d3(q);
    const double abx = b.x - a.x, aby = b.y - a.y, abz = b.z - a.z;
    const double len_sq = abx * abx + aby * aby + abz * abz;
    double t = 0;
    if (len_sq > 0) {
        t = ((p.x - a.x) * abx + (p.y - a.y) * aby + (p.z - a.z) * abz) / len_sq;
        t = t < 0 ? 0 : (t > 1 ? 1 : t);
    }
    const double dx = p.x - (a.x + abx * t), dy = p.y - (a.y + aby * t), dz = p.z - (a.z + abz * t);
    const double radius = len_sq > 0 ? s.radius0 + (static_cast<double>(s.radius1) - s.radius0) * t
                                     : fmax(s.radius0, s.radius1);
    return sqrt(dx * dx + dy * dy + dz * dz) - radius;
}

double box_distance(const Shape& s, const Vec3& q)
{
    const double qx = fabs(static_cast<double>(q.x) - s.p0.x) - s.half_extents.x;
    const double qy = fabs(static_cast<double>(q.y) - s.p0.y) - s.half_extents.y;
    const double qz = fabs(static_cast<double>(q.z) - s.p0.z) - s.half_extents.z;
    const double ox = fmax(qx, 0), oy = fmax(qy, 0), oz = fmax(qz, 0);
    return sqrt(ox * ox + oy * oy + oz * oz) + fmin(fmax(qx, fmax(qy, qz)), 0);
}

// A tapered cylinder with equal radii is a plain capped cylinder (5.9 measures the
// side radially, so only this case is an exact distance).
double cylinder_distance(const Shape& s, const Vec3& q)
{
    const D3 a = d3(s.p0), b = d3(s.p1), p = d3(q);
    const double abx = b.x - a.x, aby = b.y - a.y, abz = b.z - a.z;
    const double height = sqrt(abx * abx + aby * aby + abz * abz);
    const double along = ((p.x - a.x) * abx + (p.y - a.y) * aby + (p.z - a.z) * abz) / height;
    const double dx = p.x - (a.x + abx * along / height), dy = p.y - (a.y + aby * along / height),
                 dz = p.z - (a.z + abz * along / height);
    const double side = sqrt(dx * dx + dy * dy + dz * dz) - s.radius0;
    const double cap = fmax(-along, along - height);
    const double ox = fmax(side, 0), oy = fmax(cap, 0);
    return sqrt(ox * ox + oy * oy) + fmin(fmax(side, cap), 0);
}

Shape segment(ShapeType type, const Vec3& p0, const Vec3& p1, Real r0, Real r1)
{
    Shape s{};
    s.type = type;
    s.p0 = p0;
    s.p1 = p1;
    s.radius0 = r0;
    s.radius1 = r1;
    return s;
}

void check_shape(const Shape& shape, const ShapePools& pools, const Shape* parts, int part_count, uint64_t seed)
{
    test::Rng rng{seed};
    for (int i = 0; i < 20000; ++i) {
        const Vec3 p(rng.range(-20, 20), rng.range(-20, 20), rng.range(-20, 20));
        double expected = 1e30;
        for (int k = 0; k < part_count; ++k) {
            const Shape& part = parts[k];
            const double distance = part.type == ShapeType::Box              ? box_distance(part, p)
                                    : part.type == ShapeType::TaperedCylinder ? cylinder_distance(part, p)
                                                                              : axis_distance(part, p);
            expected = fmin(expected, distance);
        }
        // 5.9 normalises with a 1e-4 squared-length tolerance, so skip that shell.
        if (fabs(expected) < 0.02) {
            continue;
        }
        Vec3 normal;
        const Real phi = phi_with_normal(shape, pools, p, normal);
        CHECK(fabs(phi - expected) < 1e-4);
        CHECK(fabsf(normal.size() - 1) < 1e-3f);
        // Stepping back along the normal lands on the surface (exact shapes only).
        if (part_count == 1 && expected > 0.02 && parts[0].type != ShapeType::TaperedCapsule) {
            Vec3 unused;
            CHECK(fabsf(phi_with_normal(shape, pools, p - normal * phi, unused)) < 2e-2f);
        }
    }
}

// A box given as a convex (six planes, eight points) must measure like a box,
// outside the corners too.
void check_convex()
{
    const Vec3 half(5, 8, 3);
    LodView lod{};
    CollisionSettings body{};
    SelfCollisionSettings self{};
    const Real inv_m = 1;
    InstanceCollision* c = nullptr;
    CHECK(collision_create_internal(test::host(), lod, &inv_m, Vec3(0, 0, 1), body, self, &c) == AGES_OK);
    if (!c) {
        return;
    }
    CHECK(collision_reserve(*c, 1, 6, 8, 0) == AGES_OK);
    Real* planes = nullptr;
    Vec3* points = nullptr;
    CHECK(collision_slots(*c, false, 6, 8, &planes, &points));
    if (!planes || !points) {
        collision_destroy(c);
        return;
    }
    for (int i = 0; i < 6; ++i) {
        Vec3 n(0);
        n[i / 2] = (i & 1) ? Real(-1) : Real(1);
        planes[4 * i] = n.x;
        planes[4 * i + 1] = n.y;
        planes[4 * i + 2] = n.z;
        planes[4 * i + 3] = half[i / 2];
    }
    for (int i = 0; i < 8; ++i) {
        points[i] = Vec3((i & 1) ? half.x : -half.x, (i & 2) ? half.y : -half.y, (i & 4) ? half.z : -half.z);
    }
    ColliderDesc desc;
    memset(static_cast<void*>(&desc), 0, sizeof desc);
    desc.type = AGES_CLOTH_COLLIDER_CONVEX;
    desc.bone = kIndexNone;
    desc.rotation = Rotation3::identity();
    desc.plane_count = 6;
    desc.point_count = 8;
    CHECK(collision_add_instance(*c, desc));
    const ShapePools pools = collision_pools(*c);
    Shape box{};
    box.type = ShapeType::Box;
    box.half_extents = half;
    check_shape(pools.shapes[0], pools, &box, 1, 51);
    collision_destroy(c);
}

}  // namespace

int main()
{
    const int before = test::g_failures;
    Shape shapes[4] = {};
    shapes[0] = segment(ShapeType::Sphere, Vec3(1, 2, 3), Vec3(1, 2, 3), 6, 6);
    shapes[1] = segment(ShapeType::Capsule, Vec3(-5, 0, 1), Vec3(7, 3, -2), 4, 4);
    shapes[2] = segment(ShapeType::TaperedCapsule, Vec3(-6, -1, 0), Vec3(6, 1, 2), 3, 6);
    shapes[3].type = ShapeType::Box;
    shapes[3].p0 = Vec3(2, -1, 0);
    shapes[3].half_extents = Vec3(5, 8, 3);
    const ShapePools pools{shapes, nullptr, nullptr};
    for (int i = 0; i < 4; ++i) {
        check_shape(shapes[i], pools, &shapes[i], 1, 11u + static_cast<uint64_t>(i));
    }
    // Degenerate capsule and zero radius.
    const Shape point = segment(ShapeType::Capsule, Vec3(1, 1, 1), Vec3(1, 1, 1), 2, 2);
    check_shape(point, pools, &point, 1, 31);
    const Shape needle = segment(ShapeType::Capsule, Vec3(-4, 0, 0), Vec3(4, 0, 0), 0, 0);
    check_shape(needle, pools, &needle, 1, 32);
    // Union of the capsule and the sphere. Outside both, the minimum is exact.
    Shape all{};
    all.type = ShapeType::Union;
    all.first_child = 0;
    all.child_count = 2;
    check_shape(all, pools, shapes, 2, 41);
    const Shape cylinder = segment(ShapeType::TaperedCylinder, Vec3(-5, 2, -1), Vec3(6, -1, 4), 4, 4);
    check_shape(cylinder, pools, &cylinder, 1, 61);
    check_convex();
    test::report("ages_cloth_collision_phi", before);
    return test::g_failures ? 1 : 0;
}
