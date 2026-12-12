/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* The phys system: a tower, a pile on a height field that is partly respawned
 * every few seconds, a kinematic pusher, a pendulum and a probe volume, plus the
 * joint and CCD scenes. Events, contact counts and body states go into the trace. The scene is written for the
 * CLI host's space: Z up, X forward, -Y right, metres. */
#include <string.h>

#include "ages/ages_phys.h"
#include "scenarios.h"
#include "scenarios_phys_joints.h"

#define TOWER 8
#define PILE 120
#define GROUND_ID 1u
#define GEM_ID 2u
#define SIDE 25
#define BLOB_BYTES 65536

typedef struct phys_state {
    ages_phys_world world;
    ages_phys_body tower[TOWER];
    ages_phys_body pile[PILE];
    ages_phys_body ground, pusher, bob, probe;
    ages_phys_joint joint;
    uint32_t lcg; /* host-side randomness */
    phys_joints_scene joints;
} phys_state;

typedef struct blob {
    uint8_t bytes[BLOB_BYTES];
    uint64_t size;
} blob;

static ages_result AGES_CALL blob_write(void* user, const void* data, uint64_t size)
{
    blob* b = (blob*)user;
    if (size > BLOB_BYTES - b->size) return AGES_ERR_BUFFER_TOO_SMALL;
    memcpy(b->bytes + b->size, data, (size_t)size);
    b->size += size;
    return AGES_OK;
}

static ages_vec3 vec(float x, float y, float z)
{
    ages_vec3 v;
    v.x = x;
    v.y = y;
    v.z = z;
    return v;
}

/* Geometry is a host asset: cooked and registered with every image. */
static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    static blob cooked; /* too large for the stack */
    static float heights[SIDE * SIDE];
    static const float gem[6][3] = {{0.35f, 0, 0}, {-0.35f, 0, 0}, {0, 0.35f, 0},
                                    {0, -0.35f, 0}, {0, 0, 0.35f}, {0, 0, -0.35f}};
    const ages_phys_api* api = (const ages_phys_api*)target->api;
    ages_writer writer;
    ages_phys_convex_cook_desc convex;
    ages_phys_heightfield_cook_desc field;
    ages_vec3 points[6];
    ages_result r;
    (void)env;
    (void)state;

    writer.user = &cooked;
    writer.write = blob_write;

    for (int i = 0; i < 6; ++i) points[i] = vec(gem[i][0], gem[i][1], gem[i][2]);
    memset(&convex, 0, sizeof convex);
    convex.size = sizeof convex;
    convex.version = AGES_PHYS_CONVEX_COOK_DESC_VERSION;
    convex.points.data = points;
    convex.points.count = 6;
    convex.points.stride = sizeof(ages_vec3);
    convex.margin = -1;
    cooked.size = 0;
    r = api->convex_cook(target->ctx, &convex, &writer);
    if (r < 0) return r;
    r = api->geometry_register(target->ctx, GEM_ID, cooked.bytes, cooked.size, 0);
    if (r < 0) return r;

    /* A shallow bowl. */
    for (int row = 0; row < SIDE; ++row)
        for (int col = 0; col < SIDE; ++col) {
            const float x = (float)(row - SIDE / 2), y = (float)(col - SIDE / 2);
            heights[row * SIDE + col] = 0.012f * (x * x + y * y);
        }
    memset(&field, 0, sizeof field);
    field.size = sizeof field;
    field.version = AGES_PHYS_HEIGHTFIELD_COOK_DESC_VERSION;
    field.rows = SIDE;
    field.cols = SIDE;
    field.heights.data = heights;
    field.heights.count = SIDE * SIDE;
    field.heights.stride = sizeof(float);
    field.row_spacing = 1;
    field.col_spacing = 1;
    cooked.size = 0;
    r = api->heightfield_cook(target->ctx, &field, &writer);
    if (r < 0) return r;
    return api->geometry_register(target->ctx, GROUND_ID, cooked.bytes, cooked.size, 0);
}

static ages_phys_shape_desc shape_of(int32_t geom)
{
    ages_phys_shape_desc s;
    memset(&s, 0, sizeof s);
    s.local.rot.w = 1;
    s.local.scale = vec(1, 1, 1);
    s.geom = geom;
    s.flags = AGES_PHYS_SHAPE_SIM | AGES_PHYS_SHAPE_QUERY;
    s.filter.block_mask = ~0ull;
    s.filter.overlap_mask = ~0ull;
    return s;
}

static ages_phys_shape_desc box_of(float half)
{
    ages_phys_shape_desc s = shape_of(AGES_PHYS_GEOM_BOX);
    s.p0 = vec(half, half, half);
    return s;
}

static ages_result create(const ages_cli_env* env, ages_phys_world world, int32_t type, ages_vec3 pos,
                          const ages_phys_shape_desc* shape, ages_phys_body* out)
{
    const ages_phys_api* api = (const ages_phys_api*)env->system.api;
    ages_phys_body_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_PHYS_BODY_DESC_VERSION;
    d.type = type;
    d.transform.rot.w = 1;
    d.transform.pos = pos;
    d.transform.scale = vec(1, 1, 1);
    d.angular_damping = 0.5f;
    d.shapes = shape;
    d.shape_count = 1;
    return api->bodies_create(env->system.ctx, world, &d, 1, out);
}

static ages_result spawn(const ages_cli_env* env, phys_state* s, int i, float height)
{
    ages_phys_shape_desc shape;
    switch (i % 4) {
    case 0:
        shape = shape_of(AGES_PHYS_GEOM_SPHERE);
        shape.radius = 0.3f;
        break;
    case 1: shape = box_of(0.28f); break;
    case 2:
        shape = shape_of(AGES_PHYS_GEOM_CAPSULE);
        shape.radius = 0.2f;
        shape.p0 = vec(0, 0, -0.25f);
        shape.p1 = vec(0, 0, 0.25f);
        break;
    default:
        shape = shape_of(AGES_PHYS_GEOM_CONVEX);
        shape.geometry_id = GEM_ID;
        break;
    }
    shape.flags |= AGES_PHYS_SHAPE_NOTIFY;
    return create(env, s->world, AGES_PHYS_BODY_DYNAMIC,
                  vec((float)(i % 6) * 0.75f - 1.9f, (float)((i / 6) % 5) * 0.75f - 1.5f, height), &shape, &s->pile[i]);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    phys_state* s = (phys_state*)state;
    const ages_phys_api* api = (const ages_phys_api*)env->system.api;
    ages_phys_world_desc world;
    ages_phys_shape_desc shape;
    ages_phys_joint_desc joint;
    ages_result r;

    s->lcg = 12345u;
    memset(&world, 0, sizeof world);
    world.size = sizeof world;
    world.version = AGES_PHYS_WORLD_DESC_VERSION;
    world.collision_cull_distance = -1;
    r = api->world_create(env->system.ctx, &world, &s->world);
    if (r < 0) return r;

    shape = shape_of(AGES_PHYS_GEOM_HEIGHTFIELD);
    shape.geometry_id = GROUND_ID;
    r = create(env, s->world, AGES_PHYS_BODY_STATIC, vec(-(SIDE / 2), (SIDE / 2), 0), &shape, &s->ground);
    if (r < 0) return r;

    shape = box_of(0.25f);
    for (int i = 0; i < TOWER; ++i) {
        r = create(env, s->world, AGES_PHYS_BODY_DYNAMIC, vec(7, 0, 1.0f + 0.5f * (float)i), &shape, &s->tower[i]);
        if (r < 0) return r;
    }
    for (int i = 0; i < PILE; ++i) {
        r = spawn(env, s, i, 2.0f + 0.7f * (float)(i / 30));
        if (r < 0) return r;
    }
    shape = box_of(0.6f);
    r = create(env, s->world, AGES_PHYS_BODY_KINEMATIC, vec(-4, 0, 1), &shape, &s->pusher);
    if (r < 0) return r;

    shape = box_of(1.5f);
    shape.flags = AGES_PHYS_SHAPE_PROBE;
    r = create(env, s->world, AGES_PHYS_BODY_STATIC, vec(0, 0, 1.5f), &shape, &s->probe);
    if (r < 0) return r;

    shape = shape_of(AGES_PHYS_GEOM_SPHERE);
    shape.radius = 0.3f;
    r = create(env, s->world, AGES_PHYS_BODY_DYNAMIC, vec(0, 5, 6), &shape, &s->bob);
    if (r < 0) return r;
    memset(&joint, 0, sizeof joint);
    joint.size = sizeof joint;
    joint.version = AGES_PHYS_JOINT_DESC_VERSION;
    joint.body0 = s->bob;
    joint.frame0.rot.w = 1;
    joint.frame0.scale = vec(1, 1, 1);
    joint.frame1 = joint.frame0;
    joint.frame0.pos = vec(0, -2, 0);
    joint.frame1.pos = vec(0, 5, 6);
    for (int i = 0; i < 3; ++i) {
        joint.linear_motion[i] = AGES_PHYS_MOTION_LOCKED;
        joint.angular_motion[i] = AGES_PHYS_MOTION_FREE;
    }
    joint.stiffness = 1;
    joint.angular_drive_position.w = 1;
    r = api->joint_create(env->system.ctx, s->world, &joint, &s->joint);
    if (r < 0) return r;

    /* Joint and CCD scenes, clear of the ground to the right. */
    return phys_joints_setup(env, api, env->system.ctx, s->world, vec(0, -16, 0), &s->joints);
}

static ages_result frame(ages_cli_env* env, void* state)
{
    phys_state* s = (phys_state*)state;
    const ages_phys_api* api = (const ages_phys_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    ages_phys_body_cmd cmd;
    ages_phys_step_desc step;
    ages_phys_event events[64];
    ages_phys_body_state states[3];
    ages_phys_body watched[3];
    uint32_t count = 0, remaining = 0, total = 0;
    ages_result r;

    /* The pusher sweeps back and forth through the pile. */
    memset(&cmd, 0, sizeof cmd);
    cmd.body = s->pusher;
    cmd.kind = AGES_PHYS_CMD_SET_KINEMATIC_TARGET;
    cmd.q.w = 1;
    {
        const int32_t t = (int32_t)(env->frame % 480);
        cmd.p = vec(-4.0f + (float)(t < 240 ? t : 480 - t) / 30.0f, 0, 1);
    }
    r = api->bodies_apply(ctx, s->world, &cmd, 1);
    if (r < 0) return r;

    /* Throw one body now and then, and respawn a few so handles are reused. */
    s->lcg = s->lcg * 1664525u + 1013904223u;
    if (env->frame % 20 == 5) {
        memset(&cmd, 0, sizeof cmd);
        cmd.body = s->pile[(s->lcg >> 16) % PILE];
        cmd.kind = AGES_PHYS_CMD_ADD_IMPULSE;
        cmd.flags = AGES_PHYS_CMD_ACCELERATION;
        cmd.q.w = 1;
        cmd.v = vec((float)((s->lcg >> 8) % 7) - 3.0f, (float)((s->lcg >> 12) % 7) - 3.0f, 5);
        r = api->bodies_apply(ctx, s->world, &cmd, 1);
        if (r < 0) return r;
    }
    if (env->frame % 45 == 30) {
        const int i = (int)((s->lcg >> 20) % PILE);
        r = api->bodies_destroy(ctx, s->world, &s->pile[i], 1);
        if (r < 0) return r;
        r = spawn(env, s, i, 6);
        if (r < 0) return r;
        ages_cli_trace(env, &s->pile[i].id, sizeof s->pile[i].id);
    }

    r = phys_joints_frame(env, api, ctx, s->world, &s->joints);
    if (r < 0) return r;

    memset(&step, 0, sizeof step);
    step.size = sizeof step;
    step.version = AGES_PHYS_STEP_DESC_VERSION;
    step.dt = 1.0f / 60.0f;
    step.substeps = 1;
    r = api->world_step(ctx, s->world, &step);
    if (r < 0) return r;
    r = phys_joints_observe(env, api, ctx, s->world, &s->joints);
    if (r < 0) return r;

    do {
        r = api->events_drain(ctx, s->world, events, 64, &count, &remaining);
        if (r < 0) return r;
        ages_cli_trace(env, events, (uint64_t)count * sizeof events[0]);
    } while (remaining);

    r = api->contacts_get(ctx, s->world, 0, 0, &total);
    if (r < 0 && r != AGES_ERR_BUFFER_TOO_SMALL) return r;
    ages_cli_trace(env, &total, sizeof total);

    watched[0] = s->tower[TOWER - 1];
    watched[1] = s->pile[env->frame % PILE];
    watched[2] = s->bob;
    r = api->bodies_get_state(ctx, s->world, watched, 3, states);
    if (r < 0) return r;
    ages_cli_trace(env, states, sizeof states);
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_phys = {
    "phys", 0, sizeof(phys_state), assets, setup, frame, 0,
};
