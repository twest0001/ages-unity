// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Body collision alone (no cloth constraints): free particles dropped on a sphere,
// capsule, tapered capsule and box never sink deeper than 10% of the thickness
// (part of acceptance 2), and on a 30 degree slope friction 0 slides while
// friction 1 sticks (acceptance 3).
#include <math.h>
#include <string.h>

#include "ages/cloth/colliders.hpp"

#include "colliders_api.hpp"

#include "cloth_collision_common.hpp"

using namespace ages::cloth;

namespace {

constexpr int kSide = 16;
constexpr int kCount = kSide * kSide;
constexpr Real kDt = 1.0f / 60.0f;
constexpr Real kGravity = -981.0f;
constexpr Real kThickness = 1.0f;

struct Sheet {
    int count;
    Vec3 x[kCount];
    Vec3 v[kCount];
    PAndInvM p[kCount];
    Real m[kCount];
    Real inv_m[kCount];

    ParticlesRange range()
    {
        ParticlesRange r{};
        r.size = count;
        r.x = x;
        r.p_inv_m = p;
        r.v = v;
        r.m = m;
        r.inv_m = inv_m;
        return r;
    }
    void add(const Vec3& at)
    {
        x[count] = at;
        v[count] = Vec3(0);
        p[count] = PAndInvM{at, 1};
        m[count] = 1;
        inv_m[count] = 1;
        ++count;
    }
};

InstanceCollision* make_collision(const Sheet& sheet, Real friction, const ColliderDesc& desc)
{
    LodView lod{};
    lod.particle_count = sheet.count;
    CollisionSettings body{};
    body.collision_thickness = kThickness;
    body.friction_coefficient = friction;
    SelfCollisionSettings self{};
    InstanceCollision* c = nullptr;
    CHECK(collision_create_internal(test::host(), lod, sheet.inv_m, Vec3(0, 0, 1), body, self, &c) == AGES_OK);
    if (!c) {
        return nullptr;
    }
    CHECK(collision_reserve(*c, 1, 0, 0, 0) == AGES_OK);
    CHECK(collision_add_instance(*c, desc));
    collision_begin_step(*c, nullptr, 0, RigidTransform3::identity(), nullptr);
    collision_reset_start_pose(*c);
    return c;
}

// Verlet steps under gravity; returns the deepest penetration of the surface.
double run(InstanceCollision& c, Sheet& sheet, int steps)
{
    double deepest = 0;
    StepContext ctx{};
    ctx.dt = kDt;
    ctx.num_pbd_iterations = 1;
    ctx.num_substeps = 1;
    for (int step = 0; step < steps; ++step) {
        for (int i = 0; i < sheet.count; ++i) {
            sheet.v[i].z += kGravity * kDt;
            sheet.p[i].p = sheet.x[i] + sheet.v[i] * kDt;
        }
        collision_kinematic_update(c, 1, kDt);
        ParticlesRange particles = sheet.range();
        const CollisionParticlesRange colliders = collision_particles(c);
        const ShapePools pools = collision_pools(c);
        body_collision_apply(*collision_body(c), particles, colliders, pools, ctx, false, nullptr);
        for (int i = 0; i < sheet.count; ++i) {
            sheet.v[i] = (sheet.p[i].p - sheet.x[i]) / kDt;
            sheet.x[i] = sheet.p[i].p;
            const Vec3 local = colliders.r[0].unrotate_vector(sheet.x[i] - colliders.x[0]);
            Vec3 normal;
            const double phi = phi_with_normal(pools.shapes[0], pools, local, normal);
            if (-phi > deepest) {
                deepest = -phi;
            }
        }
    }
    return deepest;
}

ColliderDesc blank(int32_t type)
{
    ColliderDesc d;
    memset(static_cast<void*>(&d), 0, sizeof d);
    d.type = type;
    d.bone = kIndexNone;
    d.rotation = Rotation3::identity();
    return d;
}

void drop(const ColliderDesc& desc)
{
    static Sheet sheet;
    sheet.count = 0;
    for (int j = 0; j < kSide; ++j) {
        for (int i = 0; i < kSide; ++i) {
            sheet.add(Vec3(static_cast<Real>(i) * 2 - 15, static_cast<Real>(j) * 2 - 15, 40));
        }
    }
    InstanceCollision* c = make_collision(sheet, 0, desc);
    if (!c) {
        return;
    }
    const double deepest = run(*c, sheet, 300);
    CHECK(deepest <= 0.1 * kThickness);
    collision_destroy(c);
}

// The same sheet on a 20 x 20 x 10 box given as a convex.
void convex_drop()
{
    static Sheet sheet;
    sheet.count = 0;
    for (int j = 0; j < kSide; ++j) {
        for (int i = 0; i < kSide; ++i) {
            sheet.add(Vec3(static_cast<Real>(i) * 2 - 15, static_cast<Real>(j) * 2 - 15, 40));
        }
    }
    const Vec3 half(10, 10, 5);
    LodView lod{};
    lod.particle_count = sheet.count;
    CollisionSettings body{};
    body.collision_thickness = kThickness;
    SelfCollisionSettings self{};
    InstanceCollision* c = nullptr;
    CHECK(collision_create_internal(test::host(), lod, sheet.inv_m, Vec3(0, 0, 1), body, self, &c) == AGES_OK);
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
    ColliderDesc desc = blank(AGES_CLOTH_COLLIDER_CONVEX);
    desc.plane_count = 6;
    desc.point_count = 8;
    CHECK(collision_add_instance(*c, desc));
    collision_begin_step(*c, nullptr, 0, RigidTransform3::identity(), nullptr);
    collision_reset_start_pose(*c);
    CHECK(run(*c, sheet, 300) <= 0.1 * kThickness);
    collision_destroy(c);
}

// Distance travelled along a 30 degree slope after 40 steps.
double slide(Real friction)
{
    ColliderDesc box = blank(AGES_CLOTH_COLLIDER_BOX);
    box.half_extents = Vec3(300, 300, 5);
    box.rotation = Rotation3{0, 0.25881905f, 0, 0.96592583f};
    static Sheet sheet;
    sheet.count = 0;
    const Vec3 start = box.rotation.rotate_vector(Vec3(0, 0, 5 + kThickness));
    sheet.add(start);
    InstanceCollision* c = make_collision(sheet, friction, box);
    if (!c) {
        return -1;
    }
    run(*c, sheet, 40);
    const double travelled = (sheet.x[0] - start).size();
    collision_destroy(c);
    return travelled;
}

// A world collider added through the step path holds the sheet like an instance
// one (acceptance 5), and more than 256 report as clamped.
void world_drop()
{
    static Sheet sheet;
    sheet.count = 0;
    for (int j = 0; j < kSide; ++j) {
        for (int i = 0; i < kSide; ++i) {
            sheet.add(Vec3(static_cast<Real>(i) * 2 - 15, static_cast<Real>(j) * 2 - 15, 40));
        }
    }
    LodView lod{};
    lod.particle_count = sheet.count;
    CollisionSettings body{};
    body.collision_thickness = kThickness;
    SelfCollisionSettings self{};
    InstanceCollision* c = nullptr;
    CHECK(collision_create_internal(test::host(), lod, sheet.inv_m, Vec3(0, 0, 1), body, self, &c) == AGES_OK);
    if (!c) {
        return;
    }
    collision_units(*c).k = 1;
    collision_units(*c).inv_k = 1;
    CHECK(collision_reserve(*c, 0, 0, 0, 1) == AGES_OK);

    static ages_cloth_collider many[300];
    for (ages_cloth_collider& one : many) {
        one = ages_cloth_collider{};
        one.type = AGES_CLOTH_COLLIDER_SPHERE;
        one.radius0 = 10;
    }
    const WorldColliders crowd = collision_convert_world(*c, many, 300, RigidTransform3::identity());
    CHECK(crowd.count == 256);
    CHECK(crowd.clamped != 0);

    const WorldColliders world = collision_convert_world(*c, many, 1, RigidTransform3::identity());
    CHECK(world.count == 1);
    CHECK(world.clamped == 0);
    collision_begin_step(*c, nullptr, 0, RigidTransform3::identity(), &world);
    collision_reset_start_pose(*c);
    CHECK(run(*c, sheet, 300) <= 0.1 * kThickness);
    collision_destroy(c);
}

// A vertical capsule crosses a particle in one step at 20 m/s (acceptance 4, on one
// particle): with CCD the particle is pushed ahead, without it the capsule passes.
Real sweep(uint32_t use_ccd)
{
    LodView lod{};
    lod.particle_count = 1;
    CollisionSettings body{};
    body.collision_thickness = kThickness;
    body.use_ccd = use_ccd;
    SelfCollisionSettings self{};
    const Real inv_m = 1;
    InstanceCollision* c = nullptr;
    CHECK(collision_create_internal(test::host(), lod, &inv_m, Vec3(0, 0, 1), body, self, &c) == AGES_OK);
    if (!c) {
        return 0;
    }
    CHECK(collision_reserve(*c, 1, 0, 0, 0) == AGES_OK);
    ColliderDesc capsule = blank(AGES_CLOTH_COLLIDER_CAPSULE);
    capsule.bone = 0;
    capsule.p0 = Vec3(0, 0, -10);
    capsule.p1 = Vec3(0, 0, 10);
    capsule.radius0 = capsule.radius1 = 5;
    CHECK(collision_add_instance(*c, capsule));

    RigidTransform3 bone = RigidTransform3::identity();
    bone.translation = Vec3(-16, 0, 0);
    collision_begin_step(*c, &bone, 1, RigidTransform3::identity(), nullptr);
    collision_reset_start_pose(*c);
    collision_kinematic_update(*c, 1, kDt);
    bone.translation = Vec3(-16 + 2000 * kDt, 0, 0);
    collision_begin_step(*c, &bone, 1, RigidTransform3::identity(), nullptr);
    collision_kinematic_update(*c, 1, kDt);

    static Sheet sheet;
    sheet.count = 0;
    sheet.add(Vec3(0, 0, 0));
    ParticlesRange particles = sheet.range();
    StepContext ctx{};
    ctx.dt = kDt;
    ctx.num_pbd_iterations = 1;
    ctx.num_substeps = 1;
    body_collision_apply(*collision_body(*c), particles, collision_particles(*c), collision_pools(*c), ctx, false,
                         nullptr);
    const Real ahead = sheet.p[0].p.x - bone.translation.x;
    collision_destroy(c);
    return ahead;
}

}  // namespace

int main()
{
    int before = test::g_failures;
    ColliderDesc sphere = blank(AGES_CLOTH_COLLIDER_SPHERE);
    sphere.radius0 = 10;
    drop(sphere);
    ColliderDesc capsule = blank(AGES_CLOTH_COLLIDER_CAPSULE);
    capsule.p0 = Vec3(-10, 0, 0);
    capsule.p1 = Vec3(10, 0, 0);
    capsule.radius0 = capsule.radius1 = 6;
    drop(capsule);
    ColliderDesc tapered = capsule;
    tapered.type = AGES_CLOTH_COLLIDER_TAPERED_CAPSULE;
    tapered.radius1 = 3;
    drop(tapered);
    ColliderDesc box = blank(AGES_CLOTH_COLLIDER_BOX);
    box.half_extents = Vec3(10, 10, 5);
    drop(box);
    convex_drop();
    test::report("ages_cloth_collision_drop", before);

    before = test::g_failures;
    CHECK(slide(0) > 50);
    const double stuck = slide(1);
    CHECK(stuck >= 0 && stuck < 2);
    test::report("ages_cloth_collision_friction", before);

    before = test::g_failures;
    world_drop();
    test::report("ages_cloth_collision_world", before);

    before = test::g_failures;
    CHECK(sweep(1) > 5);
    CHECK(sweep(0) < 0);
    test::report("ages_cloth_collision_ccd", before);
    CHECK(test::g_live == 0);
    return test::g_failures ? 1 : 0;
}
