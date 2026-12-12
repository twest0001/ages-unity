/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Joint and CCD scenes for the "phys" scenario: a swinging hinge door, a hanging
 * chain, a motor, a sprung cone-twist body, a joint that breaks, and fast CCD
 * bullets at a thin wall. scenarios_phys.c includes this file and calls:
 *     phys_joints_setup    once, after its world exists
 *     phys_joints_frame    every frame, before world_step
 *     phys_joints_observe  every frame, after world_step
 * with a zeroed phys_joints_scene in its host state. The scene stays within 16 m
 * of `origin` towards the right and does not touch other bodies there. observe
 * fails the run if the door jumps or leaves its hinge, or a bullet tunnels, and
 * folds body and joint states into the trace. Events are left to the caller. */
#ifndef AGES_CLI_SCENARIOS_PHYS_JOINTS_H
#define AGES_CLI_SCENARIOS_PHYS_JOINTS_H

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ages/ages_phys.h"
#include "scenarios.h"

#define PHYS_JOINTS_CHAIN   6
#define PHYS_JOINTS_BULLETS 4
/* chain, door, rotor, cone, hanging weight, bullets */
#define PHYS_JOINTS_BODIES  (PHYS_JOINTS_CHAIN + 4 + PHYS_JOINTS_BULLETS)
#define PHYS_JOINTS_JOINTS  (PHYS_JOINTS_CHAIN + 4)

typedef struct phys_joints_scene {
    ages_phys_body bodies[PHYS_JOINTS_BODIES];   /* chain, then door, rotor, cone, weight, bullets */
    ages_phys_joint joints[PHYS_JOINTS_JOINTS];  /* chain, then hinge, motor, cone, breakable */
    ages_vec3 origin;
    ages_quat door_rot;                          /* of the last frame */
    uint32_t frames;
} phys_joints_scene;

enum {
    PHYS_JOINTS_DOOR = PHYS_JOINTS_CHAIN,
    PHYS_JOINTS_ROTOR,
    PHYS_JOINTS_CONE,
    PHYS_JOINTS_WEIGHT,
    PHYS_JOINTS_BULLET0
};

static inline ages_vec3 pj_v(float x, float y, float z)
{
    ages_vec3 v;
    v.x = x;
    v.y = y;
    v.z = z;
    return v;
}

static inline float pj_dot(ages_vec3 a, ages_vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

/* Metres along the host's right, up and forward. */
static inline ages_vec3 pj_ruf(const ages_space* s, float r, float u, float f)
{
    const float k = 1.0f / s->meters_per_unit;
    return pj_v((s->right.x * r + s->up.x * u + s->forward.x * f) * k,
                (s->right.y * r + s->up.y * u + s->forward.y * f) * k,
                (s->right.z * r + s->up.z * u + s->forward.z * f) * k);
}

static inline ages_vec3 pj_at(const ages_space* s, ages_vec3 origin, float r, float u, float f)
{
    const ages_vec3 d = pj_ruf(s, r, u, f);
    return pj_v(origin.x + d.x, origin.y + d.y, origin.z + d.z);
}

static inline ages_quat pj_identity(void)
{
    ages_quat q = {0, 0, 0, 1};
    return q;
}

/* Rotation taking +X (the joint's twist axis) onto the unit axis `to`. */
static inline ages_quat pj_x_to(ages_vec3 to)
{
    ages_quat q = {0, -to.z, to.y, 1.0f + to.x};
    float n = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (!(n > 1.0e-6f)) {
        q.y = 1;
        n = 1;
    }
    q.x /= n;
    q.y /= n;
    q.z /= n;
    q.w /= n;
    return q;
}

static inline ages_vec3 pj_rotate(ages_quat q, ages_vec3 v)
{
    const ages_vec3 t = pj_v(2 * (q.y * v.z - q.z * v.y), 2 * (q.z * v.x - q.x * v.z), 2 * (q.x * v.y - q.y * v.x));
    return pj_v(v.x + q.w * t.x + q.y * t.z - q.z * t.y, v.y + q.w * t.y + q.z * t.x - q.x * t.z,
                v.z + q.w * t.z + q.x * t.y - q.y * t.x);
}

static inline ages_phys_shape_desc pj_shape(int32_t geom)
{
    ages_phys_shape_desc s;
    memset(&s, 0, sizeof(s));
    s.local.rot = pj_identity();
    s.local.scale = pj_v(1, 1, 1);
    s.geom = geom;
    s.flags = AGES_PHYS_SHAPE_SIM | AGES_PHYS_SHAPE_QUERY;
    s.filter.block_mask = ~0ull;
    s.filter.overlap_mask = ~0ull;
    return s;
}

static inline ages_phys_shape_desc pj_sphere(const ages_space* space, float radius)
{
    ages_phys_shape_desc s = pj_shape(AGES_PHYS_GEOM_SPHERE);
    s.radius = radius / space->meters_per_unit;
    return s;
}

/* Half extents in metres along right, up, forward. */
static inline ages_phys_shape_desc pj_box(const ages_space* space, float r, float u, float f)
{
    ages_phys_shape_desc s = pj_shape(AGES_PHYS_GEOM_BOX);
    const ages_vec3 h = pj_ruf(space, r, u, f);
    s.p0 = pj_v(fabsf(h.x), fabsf(h.y), fabsf(h.z));
    return s;
}

static inline ages_result pj_body(const ages_phys_api* api, ages_plugin_ctx* ctx, ages_phys_world world, int32_t type,
                                  ages_vec3 pos, ages_phys_shape_desc shape, float mass, uint32_t flags,
                                  ages_phys_body* out)
{
    ages_phys_body_desc d;
    memset(&d, 0, sizeof(d));
    d.size = sizeof(d);
    d.version = AGES_PHYS_BODY_DESC_VERSION;
    d.type = type;
    d.flags = flags;
    if (mass > 0) {
        d.flags |= AGES_PHYS_BODY_EXPLICIT_MASS | AGES_PHYS_BODY_INERTIA_CONDITIONING;
        d.mass = mass;
    }
    d.transform.rot = pj_identity();
    d.transform.pos = pos;
    d.transform.scale = pj_v(1, 1, 1);
    d.shapes = &shape;
    d.shape_count = 1;
    return api->bodies_create(ctx, world, &d, 1, out);
}

/* Locked in every direction, to the world. */
static inline ages_phys_joint_desc pj_joint(ages_phys_body child, ages_vec3 child_pivot, ages_vec3 world_pivot)
{
    ages_phys_joint_desc d;
    int i;
    memset(&d, 0, sizeof(d));
    d.size = sizeof(d);
    d.version = AGES_PHYS_JOINT_DESC_VERSION;
    d.body0 = child;
    d.frame0.rot = pj_identity();
    d.frame0.pos = child_pivot;
    d.frame0.scale = pj_v(1, 1, 1);
    d.frame1 = d.frame0;
    d.frame1.pos = world_pivot;
    d.flags = AGES_PHYS_JOINT_LINEAR_SOLVER | AGES_PHYS_JOINT_MASS_CONDITIONING | AGES_PHYS_JOINT_PROJECTION;
    for (i = 0; i < 3; ++i) d.linear_motion[i] = d.angular_motion[i] = AGES_PHYS_MOTION_LOCKED;
    d.linear_projection = 1;
    d.stiffness = 1;
    d.parent_inv_mass_scale = 1;
    d.angular_drive_position = pj_identity();
    return d;
}

static inline void pj_command(const ages_phys_api* api, ages_plugin_ctx* ctx, ages_phys_world world,
                              ages_phys_body body, int32_t kind, ages_vec3 v, ages_vec3 p)
{
    ages_phys_body_cmd c;
    memset(&c, 0, sizeof(c));
    c.body = body;
    c.kind = kind;
    c.v = v;
    c.p = p;
    c.q = pj_identity();
    api->bodies_apply(ctx, world, &c, 1);
}

static inline ages_result phys_joints_setup(ages_cli_env* env, const ages_phys_api* api, ages_plugin_ctx* ctx,
                                            ages_phys_world world, ages_vec3 origin, phys_joints_scene* s)
{
    const ages_space* sp = env->space;
    ages_result r = AGES_OK;
    ages_phys_joint_desc d;
    ages_phys_body unused;
    int i;

    s->origin = origin;
    s->door_rot = pj_identity();

    /* Chain of six spheres hanging from a point 4 m up. */
    for (i = 0; i < PHYS_JOINTS_CHAIN && r >= 0; ++i) {
        r = pj_body(api, ctx, world, AGES_PHYS_BODY_DYNAMIC,
                    pj_at(sp, origin, 2, 4.0f - 0.4f * (float)(i + 1), 0), pj_sphere(sp, 0.1f), 1, 0, &s->bodies[i]);
        if (r < 0) break;
        d = pj_joint(s->bodies[i], pj_ruf(sp, 0, 0.4f, 0), pj_at(sp, origin, 2, 4, 0));
        if (i) {
            d.body1 = s->bodies[i - 1];
            d.frame1.pos = pj_v(0, 0, 0);
        }
        d.angular_motion[0] = d.angular_motion[1] = d.angular_motion[2] = AGES_PHYS_MOTION_FREE;
        r = api->joint_create(ctx, world, &d, &s->joints[i]);
    }

    /* Hinge door, 1 x 2 m, about the up axis at its left edge. */
    if (r >= 0)
        r = pj_body(api, ctx, world, AGES_PHYS_BODY_DYNAMIC, pj_at(sp, origin, 4.5f, 1.2f, 0),
                    pj_box(sp, 0.5f, 1.0f, 0.04f), 10, AGES_PHYS_BODY_NEVER_SLEEP, &s->bodies[PHYS_JOINTS_DOOR]);
    if (r >= 0) {
        d = pj_joint(s->bodies[PHYS_JOINTS_DOOR], pj_ruf(sp, -0.5f, 0, 0), pj_at(sp, origin, 4, 1.2f, 0));
        d.frame0.rot = d.frame1.rot = pj_x_to(sp->up);
        d.angular_motion[0] = AGES_PHYS_MOTION_LIMITED;
        d.angular_limits.x = 1.5f;
        r = api->joint_create(ctx, world, &d, &s->joints[PHYS_JOINTS_DOOR]);
    }

    /* Motor: a wheel driven about the forward axis. */
    if (r >= 0)
        r = pj_body(api, ctx, world, AGES_PHYS_BODY_DYNAMIC, pj_at(sp, origin, 6.5f, 1.5f, 0),
                    pj_box(sp, 0.4f, 0.1f, 0.1f), 2, 0, &s->bodies[PHYS_JOINTS_ROTOR]);
    if (r >= 0) {
        d = pj_joint(s->bodies[PHYS_JOINTS_ROTOR], pj_v(0, 0, 0), pj_at(sp, origin, 6.5f, 1.5f, 0));
        d.frame0.rot = d.frame1.rot = pj_x_to(sp->forward);
        d.angular_motion[0] = AGES_PHYS_MOTION_FREE;
        d.flags |= AGES_PHYS_JOINT_ANG_TWIST_VEL | AGES_PHYS_JOINT_ANG_DRIVE_ACCEL;
        d.angular_drive_damping = pj_v(20, 0, 0);
        d.angular_drive_velocity = pj_v(3, 0, 0);
        r = api->joint_create(ctx, world, &d, &s->joints[PHYS_JOINTS_ROTOR]);
    }

    /* Cone-twist body hanging, sprung back towards rest. */
    if (r >= 0)
        r = pj_body(api, ctx, world, AGES_PHYS_BODY_DYNAMIC, pj_at(sp, origin, 8, 2, 0),
                    pj_box(sp, 0.1f, 0.4f, 0.1f), 3, 0, &s->bodies[PHYS_JOINTS_CONE]);
    if (r >= 0) {
        d = pj_joint(s->bodies[PHYS_JOINTS_CONE], pj_ruf(sp, 0, 0.5f, 0), pj_at(sp, origin, 8, 2.5f, 0));
        d.frame0.rot = d.frame1.rot = pj_x_to(pj_v(-sp->up.x, -sp->up.y, -sp->up.z));
        for (i = 0; i < 3; ++i) d.angular_motion[i] = AGES_PHYS_MOTION_LIMITED;
        d.angular_limits = pj_v(0.35f, 0.6f, 0.6f);
        d.flags |= AGES_PHYS_JOINT_ANG_SLERP_POS | AGES_PHYS_JOINT_ANG_SLERP_VEL | AGES_PHYS_JOINT_ANG_DRIVE_ACCEL;
        d.angular_drive_stiffness = pj_v(0, 0, 8);
        d.angular_drive_damping = pj_v(0, 0, 0.5f);
        r = api->joint_create(ctx, world, &d, &s->joints[PHYS_JOINTS_CONE]);
    }

    /* A 5 kg weight on a 150 N joint, over a plate. */
    if (r >= 0)
        r = pj_body(api, ctx, world, AGES_PHYS_BODY_DYNAMIC, pj_at(sp, origin, 10, 1.5f, 0), pj_sphere(sp, 0.2f), 5, 0,
                    &s->bodies[PHYS_JOINTS_WEIGHT]);
    if (r >= 0)
        r = pj_body(api, ctx, world, AGES_PHYS_BODY_STATIC, pj_at(sp, origin, 10, 0, 0), pj_box(sp, 0.8f, 0.05f, 0.8f),
                    0, 0, &unused);
    if (r >= 0) {
        d = pj_joint(s->bodies[PHYS_JOINTS_WEIGHT], pj_v(0, 0, 0), pj_at(sp, origin, 10, 1.5f, 0));
        d.linear_break_force = 150.0f / sp->meters_per_unit;
        r = api->joint_create(ctx, world, &d, &s->joints[PHYS_JOINTS_WEIGHT]);
    }

    /* Bullets of 1 cm and a 1 cm wall. */
    if (r >= 0)
        r = pj_body(api, ctx, world, AGES_PHYS_BODY_STATIC, pj_at(sp, origin, 14, 1.5f, 0), pj_box(sp, 1.5f, 1.0f, 0.005f),
                    0, 0, &unused);
    for (i = 0; i < PHYS_JOINTS_BULLETS && r >= 0; ++i)
        r = pj_body(api, ctx, world, AGES_PHYS_BODY_DYNAMIC, pj_at(sp, origin, 13.4f + 0.4f * (float)i, 1.5f, -3),
                    pj_sphere(sp, 0.005f), 0, AGES_PHYS_BODY_CCD | AGES_PHYS_BODY_NO_GRAVITY,
                    &s->bodies[PHYS_JOINTS_BULLET0 + i]);
    return r;
}

static inline ages_result phys_joints_frame(ages_cli_env* env, const ages_phys_api* api, ages_plugin_ctx* ctx,
                                            ages_phys_world world, phys_joints_scene* s)
{
    const ages_space* sp = env->space;
    const uint32_t f = s->frames;
    const ages_vec3 none = pj_v(0, 0, 0);
    int i;

    /* Kick the door so that it swings between its limits; swaps land mid-swing. */
    if (f % 150 == 0) {
        const float k = (f / 150) % 2 ? -6.0f : 6.0f;
        const float u = 1.0f / (sp->meters_per_unit * sp->meters_per_unit);
        const float side = sp->handedness == AGES_HANDED_LEFT ? -1.0f : 1.0f;
        pj_command(api, ctx, world, s->bodies[PHYS_JOINTS_DOOR], AGES_PHYS_CMD_ADD_ANGULAR_IMPULSE,
                   pj_v(sp->up.x * k * u * side, sp->up.y * k * u * side, sp->up.z * k * u * side), none);
    }
    if (f % 220 == 0) {
        pj_command(api, ctx, world, s->bodies[PHYS_JOINTS_CHAIN - 1], AGES_PHYS_CMD_ADD_IMPULSE,
                   pj_ruf(sp, 2, 0, 1), none);
        pj_command(api, ctx, world, s->bodies[PHYS_JOINTS_CONE], AGES_PHYS_CMD_ADD_IMPULSE, pj_ruf(sp, 6, 0, 3), none);
    }
    if (f % 200 == 100) {
        ages_phys_joint_target t;
        memset(&t, 0, sizeof(t));
        t.joint = s->joints[PHYS_JOINTS_ROTOR];
        t.mask = AGES_PHYS_TARGET_ANGULAR_VELOCITY;
        t.angular_position = pj_identity();
        t.angular_velocity = pj_v((f / 200) % 2 ? 3.0f : -3.0f, 0, 0);
        const ages_result r = api->joints_set_targets(ctx, world, &t, 1);
        if (r < 0) return r;
    }
    /* From frame 600 the weight is pulled down past the break force. */
    if (f >= 600 && f < 605)
        pj_command(api, ctx, world, s->bodies[PHYS_JOINTS_WEIGHT], AGES_PHYS_CMD_ADD_FORCE,
                   pj_ruf(sp, 0, -200, 0), none);
    if (f % 90 == 0) {
        for (i = 0; i < PHYS_JOINTS_BULLETS; ++i) {
            const ages_phys_body b = s->bodies[PHYS_JOINTS_BULLET0 + i];
            const float forward = -3.0f - 0.7f * (float)((f / 90 + (uint32_t)i) % 5);
            pj_command(api, ctx, world, b, AGES_PHYS_CMD_SET_TRANSFORM, none,
                       pj_at(sp, s->origin, 13.4f + 0.4f * (float)i, 1.5f, forward));
            pj_command(api, ctx, world, b, AGES_PHYS_CMD_SET_LINEAR_VELOCITY, pj_ruf(sp, 0, 0, 300), none);
        }
    }
    return AGES_OK;
}

static inline ages_result phys_joints_observe(ages_cli_env* env, const ages_phys_api* api, ages_plugin_ctx* ctx,
                                              ages_phys_world world, phys_joints_scene* s)
{
    const ages_space* sp = env->space;
    ages_phys_body_state bodies[PHYS_JOINTS_BODIES];
    ages_phys_joint_state joints[PHYS_JOINTS_JOINTS];
    ages_result r = api->bodies_get_state(ctx, world, s->bodies, PHYS_JOINTS_BODIES, bodies);
    if (r >= 0) r = api->joints_get_state(ctx, world, s->joints, PHYS_JOINTS_JOINTS, joints);
    if (r < 0) return r;

    {
        const ages_transform* door = &bodies[PHYS_JOINTS_DOOR].transform;
        const ages_vec3 arm = pj_rotate(door->rot, pj_ruf(sp, -0.5f, 0, 0));
        const ages_vec3 hinge = pj_at(sp, s->origin, 4, 1.2f, 0);
        const ages_vec3 off = pj_v(door->pos.x + arm.x - hinge.x, door->pos.y + arm.y - hinge.y,
                                   door->pos.z + arm.z - hinge.z);
        float turn = fabsf(door->rot.x * s->door_rot.x + door->rot.y * s->door_rot.y + door->rot.z * s->door_rot.z +
                           door->rot.w * s->door_rot.w);
        turn = turn < 1 ? 2 * acosf(turn) : 0;
        if (turn > 0.25f || sqrtf(pj_dot(off, off)) * sp->meters_per_unit > 0.05f) {
            fprintf(stderr, "phys joints: door popped at frame %u (turned %.3f rad, %.3f m off its hinge)\n",
                    s->frames, (double)turn, (double)(sqrtf(pj_dot(off, off)) * sp->meters_per_unit));
            return AGES_ERR_INTERNAL;
        }
        s->door_rot = door->rot;
    }
    {
        int i;
        for (i = 0; i < PHYS_JOINTS_BULLETS; ++i) {
            const ages_vec3 p = bodies[PHYS_JOINTS_BULLET0 + i].transform.pos;
            const ages_vec3 d = pj_v(p.x - s->origin.x, p.y - s->origin.y, p.z - s->origin.z);
            if (pj_dot(d, sp->forward) > 0) {
                fprintf(stderr, "phys joints: bullet %d went through the wall at frame %u\n", i, s->frames);
                return AGES_ERR_INTERNAL;
            }
        }
    }

    ages_cli_trace(env, bodies, sizeof(bodies));
    ages_cli_trace(env, joints, sizeof(joints));
    ++s->frames;
    return AGES_OK;
}

#endif
