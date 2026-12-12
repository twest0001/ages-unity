// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Closed-form behaviour of single bodies.
#include "solver_common.hpp"

using namespace test;

static void free_fall(const ages_space& space)
{
    Phys p(space);
    const ages_phys_world w = p.world();
    const ages_phys_body b = p.body(w, AGES_PHYS_BODY_DYNAMIC, p.ruf(0, 100, 0), p.sphere(0.5f));
    const float dt = 1.0f / 60.0f;
    const int n = 60;
    p.step(w, n, dt);
    const ages_phys_body_state s = p.state(w, b);
    CHECK_NEAR(p.up_of(s.transform.pos), 100.0 - 9.81 * dt * dt * n * (n + 1) / 2, 1e-3);
    CHECK_NEAR(p.up_of(s.linear_velocity), -9.81 * n * dt, 1e-4);
    CHECK_NEAR(p.right_of(s.transform.pos), 0, 1e-5);
    CHECK(s.flags & AGES_PHYS_STATE_MOVED);
}

static void forces_and_impulses(const ages_space& space)
{
    Phys p(space);
    const ages_phys_world w = p.world();
    ages_phys_shape_desc s = p.box(0.5f, 0.5f, 0.5f);
    ages_phys_body_desc d = p.body_desc(AGES_PHYS_BODY_DYNAMIC, p.ruf(0, 0, 0), &s, 1);
    d.flags = AGES_PHYS_BODY_NO_GRAVITY | AGES_PHYS_BODY_EXPLICIT_MASS;
    d.mass = 2;
    const ages_phys_body b = p.create(w, d);

    ages_phys_body_info info = {};
    info.size = sizeof(info);
    info.version = AGES_PHYS_BODY_INFO_VERSION;
    CHECK_OK(p.api->body_info(p.ctx, w, b, &info));
    CHECK_NEAR(info.mass, 2, 1e-6);
    // solid cube of side 1 m: I = m a^2 / 6
    const double inertia = 2.0 * 1.0 / 6.0 / (double(p.unit) * p.unit);
    CHECK_NEAR(info.inertia.x, inertia, inertia * 1e-3);
    CHECK_NEAR(info.inertia.y, inertia, inertia * 1e-3);

    ages_phys_body_cmd c = p.cmd(b, AGES_PHYS_CMD_ADD_IMPULSE);
    c.v = p.ruf(4, 0, 0);   // 4 kg m/s to the right
    p.apply(w, c);
    p.step(w);
    CHECK_NEAR(p.right_of(p.state(w, b).linear_velocity), 2, 1e-5);

    c = p.cmd(b, AGES_PHYS_CMD_ADD_FORCE);
    c.v = p.ruf(0, 20, 0);   // 20 N for one step
    p.apply(w, c);
    p.step(w, 1, 0.1f);
    CHECK_NEAR(p.up_of(p.state(w, b).linear_velocity), 1, 1e-5);
    p.step(w, 1, 0.1f);   // forces do not persist
    CHECK_NEAR(p.up_of(p.state(w, b).linear_velocity), 1, 1e-5);

    c = p.cmd(b, AGES_PHYS_CMD_ADD_ANGULAR_IMPULSE);
    const float unit2 = p.unit * p.unit;
    c.v = mul(p.host.space.up, float(2.0 / 6.0) / unit2);   // 1 rad/s about up
    p.apply(w, c);
    p.step(w);
    CHECK_NEAR(dot(p.state(w, b).angular_velocity, p.host.space.up), 1, 1e-3);

    c = p.cmd(b, AGES_PHYS_CMD_SET_TRANSFORM);
    c.p = p.ruf(7, 8, 9);
    p.apply(w, c);
    const ages_phys_body_state t = p.state(w, b);
    CHECK_NEAR(p.right_of(t.transform.pos), 7, 1e-5);
    CHECK_NEAR(p.up_of(t.transform.pos), 8, 1e-5);
    CHECK_NEAR(p.forward_of(t.transform.pos), 9, 1e-5);
}

static void kinematic_target(const ages_space& space)
{
    Phys p(space);
    const ages_phys_world w = p.world();
    const ages_phys_body b = p.body(w, AGES_PHYS_BODY_KINEMATIC, p.ruf(0, 0, 0), p.box(0.5f, 0.5f, 0.5f));
    ages_phys_body_cmd c = p.cmd(b, AGES_PHYS_CMD_SET_KINEMATIC_TARGET);
    c.p = p.ruf(0.5f, 0.25f, 0);
    p.apply(w, c);
    p.step(w, 1, 0.1f, 4);
    ages_phys_body_state s = p.state(w, b);
    CHECK_NEAR(p.right_of(s.transform.pos), 0.5, 1e-6);
    CHECK_NEAR(p.up_of(s.transform.pos), 0.25, 1e-6);
    CHECK_NEAR(p.right_of(s.linear_velocity), 5, 1e-4);
    CHECK(s.flags & AGES_PHYS_STATE_MOVED);
    p.step(w, 1, 0.1f);
    s = p.state(w, b);
    CHECK_NEAR(p.right_of(s.transform.pos), 0.5, 1e-6);
    CHECK_NEAR(p.right_of(s.linear_velocity), 0, 1e-6);
    CHECK(!(s.flags & AGES_PHYS_STATE_MOVED));
}

static ages_phys_material material(float friction, float restitution)
{
    ages_phys_material m = {};
    m.size = sizeof(m);
    m.version = AGES_PHYS_MATERIAL_VERSION;
    m.friction = friction;
    m.restitution = restitution;
    m.density = 1000;
    m.sleep_linear_threshold = -1;
    m.sleep_angular_threshold = -1;
    m.sleep_counter_threshold = -1;
    return m;
}

// A static floor whose top face is at height 0.
static ages_phys_body floor_body(const Phys& p, ages_phys_world w, uint64_t material_id = 0,
                                 uint32_t extra_flags = 0)
{
    ages_phys_shape_desc s = p.box(10, 0.5f, 10);
    s.material_id = material_id;
    s.flags |= extra_flags;
    return p.body(w, AGES_PHYS_BODY_STATIC, p.ruf(0, -0.5f, 0), s);
}

// Rebound speed of a sphere hitting the floor at 2 m/s without gravity.
static double rebound(const ages_space& space, int mode_a, float e_a, int mode_b, float e_b)
{
    Phys p(space);
    const ages_phys_world w = p.world();
    ages_phys_material a = material(0.5f, e_a), b = material(0.5f, e_b);
    a.restitution_combine = mode_a;
    b.restitution_combine = mode_b;
    CHECK_OK(p.api->material_set(p.ctx, 1, &a));
    CHECK_OK(p.api->material_set(p.ctx, 2, &b));
    floor_body(p, w, 1);
    ages_phys_shape_desc s = p.sphere(0.25f);
    s.material_id = 2;
    ages_phys_body_desc d = p.body_desc(AGES_PHYS_BODY_DYNAMIC, p.ruf(0, 0.5f, 0), &s, 1);
    d.flags = AGES_PHYS_BODY_NO_GRAVITY;
    d.linear_velocity = p.ruf(0, -2, 0);
    const ages_phys_body ball = p.create(w, d);
    p.step(w, 60);
    return p.up_of(p.state(w, ball).linear_velocity);
}

static void combine_modes(const ages_space& space)
{
    const int avg = AGES_PHYS_COMBINE_AVERAGE, min = AGES_PHYS_COMBINE_MIN, mul = AGES_PHYS_COMBINE_MULTIPLY,
              max = AGES_PHYS_COMBINE_MAX;
    CHECK_NEAR(rebound(space, avg, 0.2f, avg, 0.8f), 2 * 0.5, 0.02);
    CHECK_NEAR(rebound(space, min, 0.2f, avg, 0.8f), 2 * 0.2, 0.02);   // the larger mode wins
    CHECK_NEAR(rebound(space, min, 0.2f, mul, 0.8f), 2 * 0.16, 0.02);
    CHECK_NEAR(rebound(space, max, 0.2f, mul, 0.8f), 2 * 0.8, 0.04);
}

static void bounce_height(const ages_space& space)
{
    Phys p(space);
    const ages_phys_world w = p.world();
    const ages_phys_material m = material(0.5f, 0.5f);
    CHECK_OK(p.api->material_set(p.ctx, 1, &m));
    floor_body(p, w, 1);
    ages_phys_shape_desc s = p.sphere(0.25f);
    s.material_id = 1;
    const double drop = 2.0, radius = 0.25;
    const ages_phys_body ball = p.body(w, AGES_PHYS_BODY_DYNAMIC, p.ruf(0, float(radius + drop), 0), s);
    const float dt = 1.0f / 240.0f;
    bool bounced = false;
    double apex = 0;
    for (int i = 0; i < 480; ++i) {
        p.step(w, 1, dt);
        const ages_phys_body_state st = p.state(w, ball);
        const double v = p.up_of(st.linear_velocity);
        if (v > 0) bounced = true;
        const double height = p.up_of(st.transform.pos) - radius;
        if (bounced && height > apex) apex = height;
        if (bounced && v < 0) break;
    }
    CHECK_NEAR(apex, 0.25 * drop, 0.02 * 0.25 * drop);
}

static ages_quat axis_angle(ages_vec3 axis, float angle)
{
    const float s = sinf(angle * 0.5f);
    return ages_quat{axis.x * s, axis.y * s, axis.z * s, cosf(angle * 0.5f)};
}

static ages_vec3 cross(ages_vec3 a, ages_vec3 b)
{
    return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

static ages_vec3 rotate(ages_quat q, ages_vec3 v)
{
    const ages_vec3 u = v3(q.x, q.y, q.z);
    const ages_vec3 t = mul(cross(u, v), 2);
    return add(add(v, mul(t, q.w)), cross(u, t));
}

// Distance in metres that a box resting on a slope travels downhill in one second.
static double slide(const ages_space& space, float angle, float friction, float static_friction)
{
    Phys p(space);
    const ages_phys_world w = p.world();
    ages_phys_material m = material(friction, 0);
    m.static_friction = static_friction;
    CHECK_OK(p.api->material_set(p.ctx, 1, &m));
    const ages_quat tilt = axis_angle(p.host.space.forward, angle);
    const ages_vec3 normal = rotate(tilt, p.host.space.up);

    ages_phys_shape_desc ground = p.box(20, 0.5f, 5);
    ground.material_id = 1;
    ages_phys_body_desc g = p.body_desc(AGES_PHYS_BODY_STATIC, mul(normal, -0.5f / p.unit), &ground, 1);
    g.transform.rot = tilt;
    p.create(w, g);

    ages_phys_shape_desc s = p.box(0.5f, 0.2f, 0.5f);
    s.material_id = 1;
    ages_phys_body_desc d = p.body_desc(AGES_PHYS_BODY_DYNAMIC, mul(normal, 0.2f / p.unit), &s, 1);
    d.transform.rot = tilt;
    d.flags = AGES_PHYS_BODY_NEVER_SLEEP;
    const ages_phys_body box = p.create(w, d);

    const ages_vec3 start = p.state(w, box).transform.pos;
    p.step(w, 60);
    const ages_vec3 moved = add(p.state(w, box).transform.pos, mul(start, -1));
    return sqrt(double(dot(moved, moved))) * p.unit;
}

static void friction_slope(const ages_space& space)
{
    // The box sticks below atan(mu) and slides above it with a = g (sin - mu cos).
    // As in 5.9, the velocity pass clamps to the dynamic cone, so that coefficient
    // sets the threshold of a resting contact.
    CHECK(slide(space, atanf(0.4f), 0.5f, 0) < 0.005);
    const float steep = atanf(0.7f);
    const double expected = 0.5 * 9.81 * (sinf(steep) - 0.5 * cosf(steep));
    CHECK_NEAR(slide(space, steep, 0.5f, 0), expected, 0.08 * expected);
}

static double height_after_fall(const ages_space& space, int variant)
{
    Phys p(space);
    const ages_phys_world w = p.world();
    ages_phys_shape_desc ground = p.box(10, 0.5f, 10);
    ground.filter.channel = 1;
    ages_phys_body_desc g = p.body_desc(AGES_PHYS_BODY_STATIC, p.ruf(0, -0.5f, 0), &ground, 1);
    if (variant == 3) g.collision_group = 3;
    if (variant == 4) ground.flags |= AGES_PHYS_SHAPE_PROBE;
    const ages_phys_body floor = p.create(w, g);

    ages_phys_shape_desc s = p.sphere(0.25f);
    if (variant == 1) s.filter.block_mask = ~(1ull << 1);
    ages_phys_body_desc d = p.body_desc(AGES_PHYS_BODY_DYNAMIC, p.ruf(0, 1, 0), &s, 1);
    if (variant == 2) d.collision_group = -1;
    if (variant == 3 || variant == 6) d.collision_group = 5;
    const ages_phys_body ball = p.create(w, d);
    if (variant == 5) {
        const ages_phys_body pair[2] = {ball, floor};
        CHECK_OK(p.api->collision_ignore(p.ctx, w, pair, 1, 1));
    }
    p.step(w, 90);
    return p.up_of(p.state(w, ball).transform.pos);
}

static void filtering(const ages_space& space)
{
    CHECK_NEAR(height_after_fall(space, 0), 0.25, 0.02);   // collides
    CHECK(height_after_fall(space, 1) < -1);               // channel not blocked
    CHECK(height_after_fall(space, 2) < -1);               // group -1: with none
    CHECK(height_after_fall(space, 3) < -1);               // different groups
    CHECK(height_after_fall(space, 4) < -1);               // probe never pushes
    CHECK(height_after_fall(space, 5) < -1);               // ignored pair
    CHECK_NEAR(height_after_fall(space, 6), 0.25, 0.02);   // group g collides with group 0
}

int main()
{
    const ages_space spaces[] = {space_ue(), space_unity(), space_godot(), space_cli()};
    for (const ages_space& space : spaces) {
        free_fall(space);
        forces_and_impulses(space);
        kinematic_target(space);
        combine_modes(space);
        bounce_height(space);
        friction_slope(space);
        filtering(space);
    }
    printf("AGES-PASS ages_phys_solver_basics\n");
    return 0;
}
