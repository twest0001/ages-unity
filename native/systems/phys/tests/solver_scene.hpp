// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Scenes shared by the state, parallel and pile tests.
#ifndef AGES_PHYS_TESTS_SOLVER_SCENE_HPP
#define AGES_PHYS_TESTS_SOLVER_SCENE_HPP

#include "solver_common.hpp"

namespace test {

constexpr uint64_t kGemGeometry = 101;
constexpr uint64_t kPitsGeometry = 102;

// Geometry is a host asset: register it again before loading state.
inline void register_geometry(const Phys& p)
{
    Blob gem;
    const float r = 0.35f;
    const ages_vec3 points[6] = {p.ruf(r, 0, 0), p.ruf(-r, 0, 0), p.ruf(0, r, 0),
                                 p.ruf(0, -r, 0), p.ruf(0, 0, r), p.ruf(0, 0, -r)};
    ages_phys_convex_cook_desc convex = {};
    convex.size = sizeof(convex);
    convex.version = AGES_PHYS_CONVEX_COOK_DESC_VERSION;
    convex.points = {points, 6, sizeof(ages_vec3), 0};
    convex.margin = -1;
    CHECK_OK(p.api->convex_cook(p.ctx, &convex, &gem.writer));
    CHECK_OK(p.api->geometry_register(p.ctx, kGemGeometry, gem.data, gem.size, 0));
}

// Sphere, box, capsule or convex by index.
inline ages_phys_shape_desc mixed_shape(const Phys& p, int i)
{
    switch (i & 3) {
    case 0: return p.sphere(0.3f);
    case 1: return p.box(0.3f, 0.25f, 0.3f);
    case 2: return p.capsule(0.2f, 0.25f);
    default: {
        ages_phys_shape_desc s = p.shape(AGES_PHYS_GEOM_CONVEX);
        s.geometry_id = kGemGeometry;
        return s;
    }
    }
}

struct Scene {
    ages_phys_world world;
    ages_phys_body platform;
    int frame = 0;
};

// Stacks, loose bodies, a probe, events, a kinematic platform, a joint, an
// ignored pair and a sleeping body over a box floor.
inline Scene mixed_scene(const Phys& p, int loose = 60)
{
    register_geometry(p);
    Scene scene;
    scene.world = p.world();
    const ages_phys_world w = scene.world;
    ages_phys_shape_desc ground = p.box(12, 0.5f, 12);
    ground.flags |= AGES_PHYS_SHAPE_NOTIFY;
    p.body(w, AGES_PHYS_BODY_STATIC, p.ruf(0, -0.5f, 0), ground);

    for (int i = 0; i < 6; ++i)
        p.body(w, AGES_PHYS_BODY_DYNAMIC, p.ruf(-5, 0.26f + 0.5f * float(i), 0), p.box(0.3f, 0.25f, 0.3f));
    ages_phys_body first_pair[2] = {};
    for (int i = 0; i < loose; ++i) {
        ages_phys_shape_desc s = mixed_shape(p, i);
        const float right = float(i % 4) * 0.55f - 0.8f + 0.02f * float(i % 7);
        const float forward = float((i / 4) % 4) * 0.55f - 0.8f + 0.015f * float(i % 5);
        const ages_phys_body b =
            p.body(w, AGES_PHYS_BODY_DYNAMIC, p.ruf(right, 1.0f + 0.7f * float(i / 16), forward), s);
        if (i < 2) first_pair[i] = b;
    }
    CHECK_OK(p.api->collision_ignore(p.ctx, w, first_pair, 1, 1));

    ages_phys_shape_desc probe = p.box(1.5f, 1.0f, 1.5f);
    probe.flags = AGES_PHYS_SHAPE_PROBE;
    p.body(w, AGES_PHYS_BODY_STATIC, p.ruf(0, 1, 0), probe);

    scene.platform = p.body(w, AGES_PHYS_BODY_KINEMATIC, p.ruf(5, 0.5f, 0), p.box(1.0f, 0.2f, 1.0f));
    p.body(w, AGES_PHYS_BODY_DYNAMIC, p.ruf(5, 1.0f, 0), p.box(0.25f, 0.25f, 0.25f));

    ages_phys_shape_desc bob = p.sphere(0.25f);
    const ages_phys_body hanging = p.body(w, AGES_PHYS_BODY_DYNAMIC, p.ruf(1.5f, 4, 4), bob);
    ages_phys_joint_desc joint = {};
    joint.size = sizeof(joint);
    joint.version = AGES_PHYS_JOINT_DESC_VERSION;
    joint.body0 = hanging;
    joint.frame0.rot = identity();
    joint.frame0.scale = v3(1, 1, 1);
    joint.frame1 = joint.frame0;
    joint.frame0.pos = p.ruf(-1.5f, 0, 0);
    joint.frame1.pos = p.ruf(0, 4, 4);
    for (int i = 0; i < 3; ++i) {
        joint.linear_motion[i] = AGES_PHYS_MOTION_LOCKED;
        joint.angular_motion[i] = AGES_PHYS_MOTION_FREE;
    }
    joint.stiffness = 1;
    joint.angular_drive_position = identity();
    ages_phys_joint handle = {};
    CHECK_OK(p.api->joint_create(p.ctx, w, &joint, &handle));

    ages_phys_shape_desc box = p.box(0.25f, 0.25f, 0.25f);
    ages_phys_body_desc asleep = p.body_desc(AGES_PHYS_BODY_DYNAMIC, p.ruf(-8, 0.25f, 5), &box, 1);
    asleep.flags = AGES_PHYS_BODY_START_ASLEEP;
    p.create(w, asleep);
    return scene;
}

// The pile's ground: a height field of shallow pits, so the bodies come to rest
// in many small heaps instead of one that can only sleep all at once.
inline void register_pits(const Phys& p)
{
    constexpr uint32_t kSide = 41;
    // Metres. The ground spans -20 to 20 and rises `depth` from the middle of a
    // pit to the saddle between two pits.
    constexpr float period = 4.0f, depth = 1.0f;
    float heights[kSide * kSide];
    for (uint32_t row = 0; row < kSide; ++row) {
        for (uint32_t col = 0; col < kSide; ++col) {
            const float k = 6.2831853f / period;
            const float h = 2.0f + cosf(k * (float(row) - 20)) + cosf(k * (float(col) - 20));
            heights[row * kSide + col] = p.m(0.5f * depth * h);
        }
    }
    ages_phys_heightfield_cook_desc field = {};
    field.size = sizeof(field);
    field.version = AGES_PHYS_HEIGHTFIELD_COOK_DESC_VERSION;
    field.rows = kSide;
    field.cols = kSide;
    field.heights = {heights, kSide * kSide, sizeof(float), 0};
    field.row_spacing = p.m(1);
    field.col_spacing = p.m(1);
    Blob ground;
    CHECK_OK(p.api->heightfield_cook(p.ctx, &field, &ground.writer));
    CHECK_OK(p.api->geometry_register(p.ctx, kPitsGeometry, ground.data, ground.size, 0));
}

// Mixed bodies dropped in 64 heaps of up to four layers of four.
inline void pile(const Phys& p, ages_phys_world w, ages_phys_body* bodies, int count)
{
    register_geometry(p);
    register_pits(p);
    ages_phys_material m = {};
    m.size = sizeof(m);
    m.version = AGES_PHYS_MATERIAL_VERSION;
    m.friction = 0.5f;
    m.restitution = 0.1f;
    m.density = 1000;
    m.sleep_linear_threshold = m.sleep_angular_threshold = -1;
    m.sleep_counter_threshold = 4;   // the UE default physical material's
    CHECK_OK(p.api->material_set(p.ctx, 1, &m));
    ages_phys_shape_desc ground = p.shape(AGES_PHYS_GEOM_HEIGHTFIELD);
    ground.geometry_id = kPitsGeometry;
    ground.material_id = 1;
    p.body(w, AGES_PHYS_BODY_STATIC, p.ruf(-20, 0, -20), ground);
    for (int i = 0; i < count; ++i) {
        const int pit = i % 64, k = i / 64;
        const float right = 4.0f * (float(pit % 8) - 3.5f) + ((k & 1) ? 0.4f : -0.4f) + 0.03f * float(i % 3);
        const float forward = 4.0f * (float(pit / 8) - 3.5f) + ((k & 2) ? 0.4f : -0.4f) + 0.02f * float(i % 7);
        ages_phys_shape_desc shape = mixed_shape(p, pit + k);
        shape.material_id = 1;
        const ages_phys_body_desc d = p.body_desc(AGES_PHYS_BODY_DYNAMIC,
                                                  p.ruf(right, 1.2f + 0.8f * float(k / 4), forward), &shape, 1);
        bodies[i] = p.create(w, d);
    }
}

// One frame: move the platform, step.
inline void advance(const Phys& p, Scene& scene, int frames = 1)
{
    for (int i = 0; i < frames; ++i) {
        const float t = float(++scene.frame) / 60.0f;
        ages_phys_body_cmd c = p.cmd(scene.platform, AGES_PHYS_CMD_SET_KINEMATIC_TARGET);
        c.p = p.ruf(5 + 0.8f * sinf(t), 0.5f, 0);
        p.apply(scene.world, c);
        p.step(scene.world);
    }
}

inline void save(const Phys& p, Blob& out) { CHECK_OK(p.desc->state_save(p.ctx, &out.writer)); }

inline bool same_bytes(const Blob& a, const Blob& b)
{
    return a.size == b.size && memcmp(a.data, b.data, a.size) == 0;
}

}  // namespace test

#endif
