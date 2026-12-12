/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_physanim: a crowd of small ragdolls driven through the real phys library,
 * which this host connects (the two never call each other). World and component
 * spaces, parent-space and world-space controls, blends, hit reactions and
 * respawns that cross hot swaps. Every output pose and body state goes into the
 * trace. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "ages/ages_phys.h"
#include "ages/ages_physanim.h"
#include "scenarios.h"

#define BONES 5
#define INSTANCES 8
#define JOINTS ((BONES - 1) * 2) /* limit joints, then one control per child */
#define LINK 0.3f                /* metres between bones */
#define RAGDOLL_ID 1ull

typedef struct blob {
    void* data;
    uint64_t size;
} blob;

typedef struct character {
    ages_physanim_instance instance;
    ages_phys_world world; /* its own: local modes need one, world mode keeps them apart */
    int32_t space;
    ages_phys_body bodies[BONES];
    ages_phys_joint joints[JOINTS];
    ages_phys_body_state states[BONES];
} character;

typedef struct physanim_state {
    blob ragdoll; /* cooked once, registered on every image */
    character characters[INSTANCES];
    ages_loader_binding phys; /* the companion is not swapped */
} physanim_state;

static ages_result AGES_CALL blob_write(void* user, const void* data, uint64_t size)
{
    blob* b = (blob*)user;
    uint8_t* grown = (uint8_t*)realloc(b->data, (size_t)(b->size + size));
    if (!grown) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(grown + b->size, data, (size_t)size);
    b->data = grown;
    b->size += size;
    return AGES_OK;
}

/* ---- maths in the host's axes ---------------------------------------------- */
static ages_vec3 add3(ages_vec3 a, ages_vec3 b)
{
    const ages_vec3 r = {a.x + b.x, a.y + b.y, a.z + b.z};
    return r;
}
static ages_vec3 scale3(ages_vec3 a, float s)
{
    const ages_vec3 r = {a.x * s, a.y * s, a.z * s};
    return r;
}
static ages_transform at(ages_vec3 pos)
{
    ages_transform t;
    memset(&t, 0, sizeof t);
    t.rot.w = 1.0f;
    t.pos = pos;
    t.scale.x = t.scale.y = t.scale.z = 1.0f;
    return t;
}
static float metres(const ages_cli_env* env, float m)
{
    return m / env->space->meters_per_unit;
}
static ages_vec3 gravity_of(const ages_cli_env* env)
{
    return scale3(env->space->up, -metres(env, 9.81f));
}

/* A vertical chain hanging from a kinematic root. */
static void reference_pose(const ages_cli_env* env, ages_transform pose[BONES])
{
    for (int i = 0; i < BONES; ++i)
        pose[i] = at(scale3(env->space->up, metres(env, 2.0f - LINK * (float)i)));
}

/* The animation: the whole chain slides and its lower bones swing about the
 * second bone. A function of the frame only, so a swap cannot change it. */
static void animate(const ages_cli_env* env, int index, ages_transform pose[BONES])
{
    reference_pose(env, pose);
    const float t = (float)env->frame / 60.0f;
    const float angle = 0.5f * sinf(t * 3.0f + (float)index);
    const float s = sinf(angle * 0.5f), c = cosf(angle * 0.5f);
    const ages_vec3 f = env->space->forward;
    const ages_vec3 slide = scale3(env->space->right, metres(env, 0.5f * sinf(t * 1.7f + (float)index)));
    const ages_vec3 pivot = pose[1].pos;
    for (int i = 2; i < BONES; ++i) {
        /* the arm hangs below the pivot; swing it about `forward` */
        const float arm = metres(env, LINK * (float)(i - 1));
        const ages_vec3 swung = add3(scale3(env->space->up, -arm * cosf(angle)),
                                     scale3(env->space->right, arm * sinf(angle)));
        pose[i].pos = add3(pivot, swung);
        pose[i].rot.x = f.x * s;
        pose[i].rot.y = f.y * s;
        pose[i].rot.z = f.z * s;
        pose[i].rot.w = c;
    }
    for (int i = 0; i < BONES; ++i) pose[i].pos = add3(pose[i].pos, slide);
}

static ages_transform component_of(const ages_cli_env* env, int index)
{
    const float t = (float)env->frame / 60.0f;
    return at(add3(scale3(env->space->forward, metres(env, 3.0f * (float)index)),
                   scale3(env->space->right, metres(env, sinf(t * 0.8f + (float)index)))));
}

/* Field by field: padding bytes are not part of what we compare. */
static void trace_transform(ages_cli_env* env, const ages_transform* t)
{
    ages_cli_trace(env, &t->rot, sizeof t->rot);
    ages_cli_trace(env, &t->pos, sizeof t->pos);
    ages_cli_trace(env, &t->scale, sizeof t->scale);
}

/* ---- assets ----------------------------------------------------------------- */
static ages_result cook(const ages_cli_env* env, const ages_loader_binding* target, blob* out)
{
    const ages_physanim_api* api = (const ages_physanim_api*)target->api;
    int32_t parents[BONES];
    uint32_t names[BONES];
    ages_transform ref[BONES];
    ages_physanim_body_def bodies[BONES];
    ages_physanim_shape_def shapes[BONES];
    ages_physanim_joint_def joints[BONES - 1];
    ages_physanim_control_def controls[BONES - 1];
    memset(bodies, 0, sizeof bodies);
    memset(shapes, 0, sizeof shapes);
    memset(joints, 0, sizeof joints);
    memset(controls, 0, sizeof controls);
    reference_pose(env, ref);

    for (int i = 0; i < BONES; ++i) {
        parents[i] = i - 1;
        names[i] = 10u + (uint32_t)i;
        bodies[i].bone = i;
        bodies[i].movement = i == 0 ? AGES_PHYSANIM_MOVEMENT_KINEMATIC : AGES_PHYSANIM_MOVEMENT_SIMULATED;
        bodies[i].first_shape = (uint32_t)i;
        bodies[i].shape_count = 1;
        bodies[i].mass = 1.0f;
        bodies[i].physics_blend_weight = 1.0f;
        bodies[i].gravity_multiplier = 1.0f;
        shapes[i].local = at(scale3(env->space->up, 0.0f));
        shapes[i].geom = AGES_PHYS_GEOM_SPHERE;
        shapes[i].radius = metres(env, 0.06f);
    }
    for (int i = 1; i < BONES; ++i) {
        ages_physanim_joint_def* j = &joints[i - 1];
        j->child_body = i;
        j->parent_body = i - 1;
        j->frame_child = at(scale3(env->space->up, 0.0f));
        j->frame_parent = at(add3(ref[i].pos, scale3(ref[i - 1].pos, -1.0f)));
        for (int k = 0; k < 3; ++k) {
            j->linear_motion[k] = AGES_PHYS_MOTION_LOCKED;
            j->angular_motion[k] = AGES_PHYS_MOTION_FREE;
        }

        ages_physanim_control_def* c = &controls[i - 1];
        c->name_id = 100u + (uint32_t)i;
        c->parent_body = i - 1;
        c->child_body = i;
        c->data.flags = AGES_PHYSANIM_CONTROL_ENABLED | AGES_PHYSANIM_CONTROL_USE_ANIMATION |
                        AGES_PHYSANIM_CONTROL_ACCELERATION;
        c->data.linear_damping_ratio = 1.0f;
        c->data.angular_strength = 8.0f;
        c->data.angular_damping_ratio = 1.0f;
    }
    /* the last control holds the tip in world space instead */
    controls[BONES - 2].parent_body = -1;
    controls[BONES - 2].data.linear_strength = 2.0f;

    ages_physanim_ragdoll_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_PHYSANIM_RAGDOLL_DESC_VERSION;
    d.bone_count = d.body_count = d.shape_count = BONES;
    d.joint_count = d.control_count = BONES - 1;
    d.filter.block_mask = ~0ull;
    d.filter.overlap_mask = ~0ull;
    d.parents = parents;
    d.ref_model = ref;
    d.bone_name_ids = names;
    d.bodies = bodies;
    d.shapes = shapes;
    d.joints = joints;
    d.controls = controls;
    const ages_writer w = {out, blob_write};
    return api->ragdoll_cook(target->ctx, &d, &w);
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    physanim_state* s = (physanim_state*)state;
    const ages_physanim_api* api = (const ages_physanim_api*)target->api;
    if (!s->ragdoll.data) {
        const ages_result r = cook(env, target, &s->ragdoll);
        if (r < 0) return r;
    }
    return api->asset_register(target->ctx, RAGDOLL_ID, s->ragdoll.data, s->ragdoll.size, AGES_ASSET_REG_COPY);
}

/* ---- spawn ------------------------------------------------------------------ */
static ages_result spawn(ages_cli_env* env, physanim_state* s, int index)
{
    character* c = &s->characters[index];
    const ages_physanim_api* a = (const ages_physanim_api*)env->system.api;
    const ages_phys_api* p = (const ages_phys_api*)s->phys.api;
    ages_plugin_ctx* ac = env->system.ctx;
    ages_plugin_ctx* pc = s->phys.ctx;
    c->space = index % 2 ? AGES_PHYSANIM_SPACE_COMPONENT : AGES_PHYSANIM_SPACE_WORLD;

    ages_phys_world_desc wd;
    memset(&wd, 0, sizeof wd);
    wd.size = sizeof wd;
    wd.version = AGES_PHYS_WORLD_DESC_VERSION;
    wd.flags = AGES_PHYS_WORLD_EXPLICIT_GRAVITY;
    if (c->space == AGES_PHYSANIM_SPACE_WORLD) wd.gravity = gravity_of(env);
    wd.collision_cull_distance = -1.0f;
    ages_result r = p->world_create(pc, &wd, &c->world);
    if (r < 0) return r;

    ages_physanim_instance_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_PHYSANIM_INSTANCE_DESC_VERSION;
    d.ragdoll = RAGDOLL_ID;
    d.sim_space = c->space;
    d.scale = 1.0f;
    r = a->instance_create(ac, &d, &c->instance);
    if (r < 0) return r;

    ages_transform pose[BONES];
    animate(env, index, pose);
    const ages_transform component = component_of(env, index);
    ages_phys_body_desc bodies[BONES];
    ages_phys_shape_desc shapes[BONES];
    r = a->instance_build_bodies(ac, c->instance, &component, pose, bodies, BONES, shapes, BONES);
    if (r >= 0) r = p->bodies_create(pc, c->world, bodies, BONES, c->bodies);
    if (r >= 0) r = a->instance_bind_bodies(ac, c->instance, c->bodies, BONES);
    ages_phys_joint_desc joints[JOINTS];
    if (r >= 0) r = a->instance_build_joints(ac, c->instance, joints, JOINTS);
    for (int j = 0; r >= 0 && j < JOINTS; ++j) r = p->joint_create(pc, c->world, &joints[j], &c->joints[j]);
    if (r >= 0) r = a->instance_bind_joints(ac, c->instance, c->joints, JOINTS);
    if (r >= 0) r = p->bodies_get_state(pc, c->world, c->bodies, BONES, c->states);
    return r;
}

static ages_result setup(ages_cli_env* env, void* state)
{
    physanim_state* s = (physanim_state*)state;
    ages_loader_plugin* phys = 0;
    ages_result r = ages_loader_find("phys", &phys);
    if (r >= 0) r = ages_loader_get(phys, &s->phys);
    for (int i = 0; r >= 0 && i < INSTANCES; ++i) r = spawn(env, s, i);
    return r;
}

/* ---- one frame -------------------------------------------------------------- */
static ages_result frame(ages_cli_env* env, void* state)
{
    physanim_state* s = (physanim_state*)state;
    const ages_physanim_api* a = (const ages_physanim_api*)env->system.api;
    const ages_phys_api* p = (const ages_phys_api*)s->phys.api;
    ages_plugin_ctx* ac = env->system.ctx;
    ages_plugin_ctx* pc = s->phys.ctx;
    const float dt = 1.0f / 60.0f;

    /* MAIN-thread changes, spread so that some are mid-way at every swap. */
    const int target = (int)(env->frame / 23 % INSTANCES);
    ages_result r = AGES_OK;
    if (env->frame % 23 == 5)
        r = a->blend(ac, s->characters[target].instance, 0, AGES_PHYSANIM_UPDATE_TARGET_ALL,
                     env->frame / 23 % 2 ? 1.0f : 0.25f, 0.4f, AGES_EASE_CUBIC_IN_OUT);
    if (r < 0) return r;
    if (env->frame % 97 == 96) { /* handle reuse crosses swaps */
        character* c = &s->characters[target];
        r = a->instance_destroy(ac, c->instance);
        if (r >= 0) r = p->world_destroy(pc, c->world);
        if (r >= 0) r = spawn(env, s, target);
        if (r < 0) return r;
        ages_cli_trace(env, &c->instance, sizeof c->instance);
    }

    ages_transform pose[INSTANCES][BONES], out[INSTANCES][BONES];
    ages_phys_body_cmd commands[INSTANCES][BONES * AGES_PHYSANIM_COMMANDS_PER_BODY];
    ages_phys_joint_target targets[INSTANCES][BONES - 1];
    ages_physanim_joint_update updates[INSTANCES][BONES - 1];
    ages_physanim_pre_item pre[INSTANCES];
    ages_physanim_post_item post[INSTANCES];
    memset(pre, 0, sizeof pre);
    memset(post, 0, sizeof post);
    memset(commands, 0, sizeof commands);
    memset(targets, 0, sizeof targets);
    memset(updates, 0, sizeof updates);
    for (int i = 0; i < INSTANCES; ++i) {
        character* c = &s->characters[i];
        animate(env, i, pose[i]);
        pre[i].instance = c->instance;
        pre[i].dt = dt;
        pre[i].component = component_of(env, i);
        pre[i].gravity = gravity_of(env);
        pre[i].pose_model = pose[i];
        pre[i].body_states = c->states;
        pre[i].out_commands = commands[i];
        pre[i].out_targets = targets[i];
        pre[i].out_joint_updates = updates[i];
        pre[i].command_capacity = BONES * AGES_PHYSANIM_COMMANDS_PER_BODY;
        pre[i].target_capacity = pre[i].joint_update_capacity = BONES - 1;
    }
    /* uneven ranges, as a job system would split them */
    for (uint32_t begin = 0; begin < INSTANCES; begin += 3) {
        r = a->pre_range(ac, pre, begin, begin + 3 < INSTANCES ? begin + 3 : INSTANCES);
        if (r < 0) return r;
    }

    for (int i = 0; i < INSTANCES; ++i) {
        character* c = &s->characters[i];
        r = p->bodies_apply(pc, c->world, commands[i], pre[i].command_count);
        for (uint32_t u = 0; r >= 0 && u < pre[i].joint_update_count; ++u)
            r = p->joint_set(pc, c->world, updates[i][u].joint, &updates[i][u].desc);
        if (r >= 0 && pre[i].target_count)
            r = p->joints_set_targets(pc, c->world, targets[i], pre[i].target_count);
        const ages_phys_step_desc step = {sizeof(step), AGES_PHYS_STEP_DESC_VERSION, dt, 1, 0, 0};
        if (r >= 0) r = p->world_step(pc, c->world, &step);
        if (r >= 0) r = p->bodies_get_state(pc, c->world, c->bodies, BONES, c->states);
        if (r < 0) return r;
        for (int b = 0; b < BONES; ++b) {
            trace_transform(env, &c->states[b].transform);
            ages_cli_trace(env, &c->states[b].linear_velocity, sizeof c->states[b].linear_velocity);
            ages_cli_trace(env, &c->states[b].angular_velocity, sizeof c->states[b].angular_velocity);
        }

        post[i].instance = c->instance;
        post[i].alpha = 1.0f;
        post[i].component = pre[i].component;
        post[i].pose_model = pose[i];
        post[i].body_states = c->states;
        post[i].out_pose_model = out[i];
    }
    r = a->post_range(ac, post, 0, INSTANCES);
    if (r < 0) return r;
    for (int i = 0; i < INSTANCES; ++i)
        for (int b = 0; b < BONES; ++b) {
            const ages_transform* t = &out[i][b];
            trace_transform(env, t);
            /* a broken pose would match across swaps too */
            if (!isfinite(t->pos.x + t->pos.y + t->pos.z + t->rot.x + t->rot.y + t->rot.z + t->rot.w))
                return AGES_ERR_INTERNAL;
        }
    return AGES_OK;
}

static void teardown(ages_cli_env* env, void* state)
{
    physanim_state* s = (physanim_state*)state;
    (void)env;
    free(s->ragdoll.data);
}

static const char* const companions[] = {"phys", 0};

const ages_cli_scenario ages_cli_scenario_physanim = {
    "physanim", companions, sizeof(physanim_state), assets, setup, frame, teardown,
};
