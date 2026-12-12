/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Destruction as a host drives it: a brick wall cooked through the builder, a toy
 * physics (translation only, a ground plane, impact contacts), scripted strikes
 * and a rebuild every ten seconds. Ops, events and piece transforms go into the
 * trace, so swaptest covers bodies, strain and removal across a hot swap. */
#include <string.h>

#include "ages/ages_destruct.h"
#include "scenarios.h"

#define TRY(call)                    \
    do {                             \
        const ages_result r_ = call; \
        if (r_ < 0) return r_;       \
    } while (0)

#define DT (1.0f / 60.0f)
#define MAX_BODIES 96
#define MAX_PIECES 64
#define BLOB_CAP (1u << 18)
#define ASSET_ID 1u
#define HALF_BRICK_M 0.25f

typedef struct toy_body {
    ages_destruct_body id;
    ages_transform transform;
    ages_vec3 velocity;
    float mass;
    float low;      /* lowest point above the body origin, along up */
    int32_t type;
    uint32_t shape; /* index of the lowest shape */
    uint32_t _pad0;
} toy_body;

typedef struct destruct_host {
    ages_destruct_world world;
    ages_destruct_object wall;
    uint64_t blob_size;
    uint32_t body_count;
    uint32_t _pad0;
    toy_body bodies[MAX_BODIES];
    uint8_t blob[BLOB_CAP];
} destruct_host;

static float dot3(ages_vec3 a, ages_vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

/* Scene metres (forward, right, up) -> host units. */
static ages_vec3 scene(const ages_space* s, float forward, float right, float up)
{
    const float k = 1.0f / s->meters_per_unit;
    ages_vec3 v;
    v.x = (forward * s->forward.x + right * s->right.x + up * s->up.x) * k;
    v.y = (forward * s->forward.y + right * s->right.y + up * s->up.y) * k;
    v.z = (forward * s->forward.z + right * s->right.z + up * s->up.z) * k;
    return v;
}

static ages_result AGES_CALL write_blob(void* user, const void* data, uint64_t size)
{
    destruct_host* h = (destruct_host*)user;
    if (h->blob_size + size > BLOB_CAP) return AGES_ERR_BUFFER_TOO_SMALL;
    memcpy(h->blob + h->blob_size, data, (size_t)size);
    h->blob_size += size;
    return AGES_OK;
}

/* A wall 4 m long, 2 m high and 0.5 m thick, in bricks. */
static ages_result cook_wall(ages_cli_env* env, destruct_host* h, const ages_destruct_api* api, ages_plugin_ctx* ctx)
{
    static const uint32_t indices[36] = {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4,
                                         2, 3, 7, 2, 7, 6, 1, 2, 6, 1, 6, 5, 0, 4, 7, 0, 7, 3};
    ages_vec3 corners[8];
    for (uint32_t i = 0; i < 8u; ++i) {
        const float right = (i == 1u || i == 2u || i == 5u || i == 6u) ? 2.0f : -2.0f;
        const float forward = (i == 2u || i == 3u || i == 6u || i == 7u) ? 0.25f : -0.25f;
        corners[i] = scene(env->space, forward, right, i >= 4u ? 2.0f : 0.0f);
    }
    ages_destruct_mesh_desc mesh;
    memset(&mesh, 0, sizeof(mesh));
    mesh.size = sizeof(mesh);
    mesh.version = AGES_DESTRUCT_MESH_DESC_VERSION;
    mesh.positions.data = corners;
    mesh.positions.count = 8;
    mesh.positions.stride = sizeof(ages_vec3);
    mesh.indices.data = indices;
    mesh.indices.count = 36;
    mesh.indices.stride = sizeof(uint32_t);
    ages_destruct_builder builder;
    TRY(api->builder_create(ctx, &mesh, &builder));

    ages_destruct_fracture_desc fracture;
    memset(&fracture, 0, sizeof(fracture));
    fracture.size = sizeof(fracture);
    fracture.version = AGES_DESTRUCT_FRACTURE_DESC_VERSION;
    fracture.method = AGES_DESTRUCT_FRACTURE_BRICK;
    fracture.seed = 3;
    fracture.interior_material = 1;
    fracture.brick_size.x = fracture.brick_size.y = fracture.brick_size.z = 0.5f / env->space->meters_per_unit;
    fracture.brick_rotation.w = 1.0f;
    ages_destruct_fracture_report report;
    TRY(api->builder_fracture(ctx, builder, &fracture, &report));

    ages_destruct_cook_desc cook;
    TRY(api->default_cook(ctx, &cook));
    cook.threshold_count = 1;
    cook.thresholds[0] = 200.0f / env->space->meters_per_unit;
    cook.removal_flags = AGES_DESTRUCT_REMOVE_ON_SLEEP;
    cook.sleep_time[0] = 2.0f;
    cook.sleep_time[1] = 3.0f;
    const ages_writer writer = {h, write_blob};
    h->blob_size = 0;
    TRY(api->builder_cook(ctx, builder, &cook, &writer));
    return api->builder_destroy(ctx, builder);
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    destruct_host* h = (destruct_host*)state;
    const ages_destruct_api* api = (const ages_destruct_api*)target->api;
    if (!h->blob_size) TRY(cook_wall(env, h, api, target->ctx));
    return api->asset_register(target->ctx, ASSET_ID, h->blob, h->blob_size);
}

static toy_body* find_body(destruct_host* h, uint64_t id)
{
    for (uint32_t i = 0; i < h->body_count; ++i)
        if (h->bodies[i].id.id == id) return &h->bodies[i];
    return 0;
}

/* Where the body's lowest brick is. */
static ages_result measure(ages_cli_env* env, destruct_host* h, toy_body* b)
{
    const ages_destruct_api* api = (const ages_destruct_api*)env->system.api;
    ages_destruct_body_shape shapes[MAX_PIECES];
    uint32_t count = 0;
    TRY(api->body_shapes(env->system.ctx, h->world, b->id, shapes, MAX_PIECES, &count));
    b->low = 0.0f;
    b->shape = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const float low = dot3(shapes[i].local.pos, env->space->up) - HALF_BRICK_M / env->space->meters_per_unit;
        if (!i || low < b->low) {
            b->low = low;
            b->shape = i;
        }
    }
    return AGES_OK;
}

static ages_result apply_ops(ages_cli_env* env, destruct_host* h)
{
    const ages_destruct_api* api = (const ages_destruct_api*)env->system.api;
    ages_destruct_op ops[32];
    uint32_t count = 0, remaining = 0;
    do {
        TRY(api->ops_drain(env->system.ctx, h->world, ops, 32, &count, &remaining));
        ages_cli_trace(env, ops, (uint64_t)count * sizeof(ops[0]));
        for (uint32_t i = 0; i < count; ++i) {
            const ages_destruct_op* op = &ops[i];
            toy_body* b = find_body(h, op->body.id);
            if (op->kind == AGES_DESTRUCT_OP_BODY_CREATE && !b && h->body_count < MAX_BODIES) {
                b = &h->bodies[h->body_count++];
                memset(b, 0, sizeof(*b));
                b->id = op->body;
                b->transform = op->transform;
                b->velocity = op->linear_velocity;
                b->mass = op->mass;
                b->type = op->type;
                /* A later op in the queue may already have destroyed it. */
                if (measure(env, h, b) < 0) b->low = 0.0f;
                continue;
            }
            if (!b) continue;
            if (op->kind == AGES_DESTRUCT_OP_BODY_SET_SHAPES) {
                b->mass = op->mass;
                if (measure(env, h, b) < 0) b->low = 0.0f;
            } else if (op->kind == AGES_DESTRUCT_OP_BODY_SET_TYPE) {
                b->type = op->type;
            } else if (op->kind == AGES_DESTRUCT_OP_BODY_DESTROY) {
                *b = h->bodies[--h->body_count];
            }
        }
    } while (remaining && count);

    ages_destruct_event events[32];
    do {
        TRY(api->events_drain(env->system.ctx, h->world, events, 32, &count, &remaining));
        ages_cli_trace(env, events, (uint64_t)count * sizeof(events[0]));
    } while (remaining && count);
    return AGES_OK;
}

static ages_result spawn_wall(ages_cli_env* env, destruct_host* h)
{
    const ages_destruct_api* api = (const ages_destruct_api*)env->system.api;
    ages_destruct_object_desc d;
    memset(&d, 0, sizeof(d));
    d.size = sizeof(d);
    d.version = AGES_DESTRUCT_OBJECT_DESC_VERSION;
    d.asset_id = ASSET_ID;
    d.user = 1;
    d.transform.rot.w = 1.0f;
    d.transform.scale.x = d.transform.scale.y = d.transform.scale.z = 1.0f;
    TRY(api->object_create(env->system.ctx, h->world, &d, &h->wall));
    return apply_ops(env, h);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    destruct_host* h = (destruct_host*)state;
    const ages_destruct_api* api = (const ages_destruct_api*)env->system.api;
    ages_destruct_world_desc d;
    memset(&d, 0, sizeof(d));
    d.size = sizeof(d);
    d.version = AGES_DESTRUCT_WORLD_DESC_VERSION;
    d.max_releases_per_step = 8;
    TRY(api->world_create(env->system.ctx, &d, &h->world));
    return spawn_wall(env, h);
}

static ages_result frame_step(ages_cli_env* env, void* state)
{
    destruct_host* h = (destruct_host*)state;
    const ages_destruct_api* api = (const ages_destruct_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const ages_space* space = env->space;
    const float gravity = 9.81f / space->meters_per_unit;

    if (env->frame && env->frame % 600u == 0) {
        TRY(api->object_destroy(ctx, h->world, h->wall));
        TRY(apply_ops(env, h));
        TRY(spawn_wall(env, h));
    }

    /* The toy physics step: fall, stop at the ground, report hard landings. */
    ages_destruct_body_state states[MAX_BODIES];
    ages_destruct_contact contacts[MAX_BODIES + 1];
    uint32_t contact_count = 0;
    memset(states, 0, sizeof(states));
    memset(contacts, 0, sizeof(contacts));
    for (uint32_t i = 0; i < h->body_count; ++i) {
        toy_body* b = &h->bodies[i];
        if (b->type == AGES_DESTRUCT_BODY_DYNAMIC) {
            b->velocity.x -= space->up.x * gravity * DT;
            b->velocity.y -= space->up.y * gravity * DT;
            b->velocity.z -= space->up.z * gravity * DT;
            b->transform.pos.x += b->velocity.x * DT;
            b->transform.pos.y += b->velocity.y * DT;
            b->transform.pos.z += b->velocity.z * DT;
            const float height = dot3(b->transform.pos, space->up) + b->low;
            if (height <= 0.0f) {
                const float speed = -dot3(b->velocity, space->up);
                b->transform.pos.x -= space->up.x * height;
                b->transform.pos.y -= space->up.y * height;
                b->transform.pos.z -= space->up.z * height;
                memset(&b->velocity, 0, sizeof(b->velocity));
                if (speed > 1.0f / space->meters_per_unit) {
                    ages_destruct_contact* c = &contacts[contact_count++];
                    c->body = b->id;
                    c->shape = b->shape;
                    c->position = b->transform.pos;
                    c->impulse = b->mass * speed;
                }
            }
        }
        states[i].body = b->id;
        states[i].transform = b->transform;
        states[i].linear_velocity = b->velocity;
        if (dot3(b->velocity, b->velocity) == 0.0f) states[i].flags = AGES_DESTRUCT_STATE_SLEEPING;
    }
    TRY(api->bodies_set_state(ctx, h->world, states, h->body_count));

    /* A strike on one of the first body's bricks every two seconds. */
    if (env->frame % 120u == 30u && h->body_count) {
        ages_destruct_contact* c = &contacts[contact_count++];
        c->body = h->bodies[0].id;
        c->shape = 0;
        c->position = scene(space, 0.0f, 0.0f, 1.0f);
        c->impulse = 2000.0f / space->meters_per_unit;
    }
    TRY(api->contacts_add(ctx, h->world, contacts, contact_count));

    ages_destruct_step_desc step;
    memset(&step, 0, sizeof(step));
    step.size = sizeof(step);
    step.version = AGES_DESTRUCT_STEP_DESC_VERSION;
    step.dt = DT;
    TRY(api->step(ctx, h->world, &step));
    TRY(apply_ops(env, h));

    if (env->frame % 8u == 0) {
        ages_transform pieces[MAX_PIECES];
        const uint32_t first = 0;
        ages_destruct_object_info info;
        memset(&info, 0, sizeof(info));
        info.size = sizeof(info);
        info.version = AGES_DESTRUCT_OBJECT_INFO_VERSION;
        TRY(api->object_info(ctx, h->world, h->wall, &info));
        ages_cli_trace(env, &info, sizeof(info));
        ages_destruct_pieces_batch batch;
        memset(&batch, 0, sizeof(batch));
        batch.world = h->world;
        batch.objects.data = &h->wall;
        batch.objects.count = 1;
        batch.objects.stride = sizeof(h->wall);
        batch.first_slot.data = &first;
        batch.first_slot.count = 1;
        batch.first_slot.stride = sizeof(first);
        batch.out.data = pieces;
        batch.out.count = MAX_PIECES;
        batch.out.stride = sizeof(pieces[0]);
        TRY(api->pieces_write_range(ctx, &batch, 0, 1));
        ages_cli_trace(env, pieces, (uint64_t)info.node_count * sizeof(pieces[0]));
    }
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_destruct = {
    "destruct", 0, sizeof(destruct_host), assets, setup, frame_step, 0,
};
