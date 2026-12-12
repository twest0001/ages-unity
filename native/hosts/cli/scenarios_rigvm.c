/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Rig graph: a 20-bone chain in the CLI's right-handed Z-up space. Two bones aim
 * at a moving target, one directly and one through a Verlet spring, so node
 * state has to survive a swap. The output poses are traced.
 */
#include <stdio.h>
#include <string.h>

#include "ages/ages_rigvm.h"
#include "scenarios.h"

#define BONES 20
#define HIERARCHY_ID 1u
#define PROGRAM_ID 2u

typedef struct blob {
    uint64_t size;
    uint64_t pad;        /* asset_register wants 16-byte aligned blobs */
    uint64_t data[2048]; /* 16 KiB */
} blob;

typedef struct rigvm_state {
    blob hierarchy; /* first: calloc's alignment carries to the blob data */
    blob program;
    ages_rigvm_instance inst;
    ages_transform pose[BONES];
} rigvm_state;

static ages_result AGES_CALL blob_write(void* user, const void* data, uint64_t size)
{
    blob* b = (blob*)user;
    if (size > sizeof b->data) return AGES_ERR_BUFFER_TOO_SMALL;
    memcpy(b->data, data, (size_t)size);
    b->size = size;
    return AGES_OK;
}

static ages_transform at(float x, float y, float z)
{
    ages_transform t;
    memset(&t, 0, sizeof t);
    t.rot.w = 1.0f;
    t.pos.x = x;
    t.pos.y = y;
    t.pos.z = z;
    t.scale.x = t.scale.y = t.scale.z = 1.0f;
    return t;
}

static ages_result cook(ages_cli_env* env, rigvm_state* s)
{
    const ages_rigvm_api* api = (const ages_rigvm_api*)env->system.api;
    ages_rigvm_element_desc bones[BONES];
    char names[BONES][16];
    memset(bones, 0, sizeof bones);
    for (int i = 0; i < BONES; ++i) {
        snprintf(names[i], sizeof names[i], "b%d", i);
        bones[i].name = names[i];
        bones[i].kind = AGES_RIGVM_ELEMENT_BONE;
        bones[i].parent = i - 1;
        bones[i].initial_local = at(i ? 0.1f : 0.0f, 0.0f, 0.0f);
        bones[i].initial_value = at(0.0f, 0.0f, 0.0f);
        s->pose[i] = bones[i].initial_local;
    }
    ages_rigvm_hierarchy_desc h = {sizeof h, AGES_RIGVM_HIERARCHY_DESC_VERSION, BONES, 0, bones};
    const ages_writer hw = {&s->hierarchy, blob_write};
    ages_result r = api->hierarchy_cook(env->system.ctx, &h, &hw);
    if (r < 0) return r;

    /* solve -> aim b5 at "target" -> aim b10 at the sprung target */
    ages_rigvm_node_desc nodes[7];
    memset(nodes, 0, sizeof nodes);
    const char* types[7] = {"event.solve", "rig.item", "rig.item", "var.get",
                            "sim.verlet.vec3", "rig.aim", "rig.aim"};
    for (int i = 0; i < 7; ++i) {
        nodes[i].type_id = ages_name_id(types[i]);
        nodes[i].node_id = (uint32_t)i + 1u;
    }
    nodes[3].value_type = AGES_RIGVM_TYPE_VEC3;
    const ages_rigvm_link_desc links[7] = {
        {0, 0, 5, 0}, {5, 12, 6, 0}, {1, 2, 5, 1}, {2, 2, 6, 1}, {3, 0, 5, 3}, {3, 0, 4, 0}, {4, 5, 6, 3},
    };
    ages_rigvm_default_desc defaults[4];
    memset(defaults, 0, sizeof defaults);
    for (int i = 0; i < 2; ++i) {
        defaults[2 * i].node = 1u + (uint32_t)i;
        defaults[2 * i].pin = 0;
        defaults[2 * i].type = AGES_RIGVM_TYPE_INT;
        defaults[2 * i].value[0] = AGES_RIGVM_ELEMENT_BONE;
        defaults[2 * i + 1].node = 1u + (uint32_t)i;
        defaults[2 * i + 1].pin = 1;
        defaults[2 * i + 1].type = AGES_RIGVM_TYPE_NAME;
        defaults[2 * i + 1].value[0] = ages_name_id(i ? "b10" : "b5");
    }
    ages_rigvm_variable_desc target;
    memset(&target, 0, sizeof target);
    target.name = "target";
    target.type = AGES_RIGVM_TYPE_VEC3;
    ages_rigvm_graph_desc g = {sizeof g, AGES_RIGVM_GRAPH_DESC_VERSION, 7, 7, 4, 1,
                               nodes, links, defaults, &target};
    ages_rigvm_diagnostic diagnostics[8];
    uint32_t count = 0;
    const ages_writer pw = {&s->program, blob_write};
    r = api->compile(env->system.ctx, &g, diagnostics, 8, &count, &pw);
    for (uint32_t i = 0; r < 0 && i < count && i < 8; ++i) printf("rigvm: %s\n", diagnostics[i].message);
    return r;
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    rigvm_state* s = (rigvm_state*)state;
    const ages_rigvm_api* api = (const ages_rigvm_api*)target->api;
    if (s->program.size == 0) {
        const ages_result r = cook(env, s);
        if (r < 0) return r;
    }
    ages_result r = api->asset_register(target->ctx, HIERARCHY_ID, s->hierarchy.data, s->hierarchy.size, 0);
    if (r < 0) return r;
    return api->asset_register(target->ctx, PROGRAM_ID, s->program.data, s->program.size, 0);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    rigvm_state* s = (rigvm_state*)state;
    const ages_rigvm_api* api = (const ages_rigvm_api*)env->system.api;
    ages_rigvm_instance_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_RIGVM_INSTANCE_DESC_VERSION;
    d.program = PROGRAM_ID;
    d.hierarchy = HIERARCHY_ID;
    d.seed = 1;
    return api->instance_create(env->system.ctx, &d, &s->inst);
}

static ages_result frame(ages_cli_env* env, void* state)
{
    rigvm_state* s = (rigvm_state*)state;
    const ages_rigvm_api* api = (const ages_rigvm_api*)env->system.api;
    ages_rigvm_value v;
    memset(&v, 0, sizeof v);
    v.inst = s->inst;
    v.name_id = ages_name_id("target");
    v.type = AGES_RIGVM_TYPE_VEC3;
    /* A triangle wave: no libm, so every build computes the same target. */
    const uint32_t phase = env->frame % 120u;
    const float wave = (float)(phase < 60u ? phase : 120u - phase) / 60.0f - 0.5f;
    const float p[3] = {1.0f, wave, 0.5f};
    memcpy(v.value, p, sizeof p);
    ages_result r = api->set_variables(env->system.ctx, &v, 1);
    if (r < 0) return r;

    ages_transform out[BONES];
    ages_rigvm_item item;
    memset(&item, 0, sizeof item);
    item.inst = s->inst;
    item.in_local = s->pose;
    item.out_local = out;
    item.root_to_world = at(0.0f, 0.0f, 0.0f);
    item.time = env->frame / 60.0;
    item.delta_time = 1.0f / 60.0f;
    item.bone_count = BONES;
    ages_rigvm_frame f = {sizeof f, AGES_RIGVM_FRAME_VERSION, 1, 0, &item};
    r = api->frame_begin(env->system.ctx, &f);
    if (r < 0) return r;
    api->evaluate_range(env->system.ctx, &f, 0, 1, 0);
    r = api->frame_end(env->system.ctx, &f);
    if (r < 0) return r;
    if (item.result < 0) return item.result;
    ages_cli_trace(env, out, sizeof out);
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_rigvm = {
    "rigvm", 0, sizeof(rigvm_state), assets, setup, frame, 0,
};
