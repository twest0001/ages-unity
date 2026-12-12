/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_animgraph: 32 instances of one graph (a two-state machine and a blend
 * space, blended, under a montage slot) on a 16-bone skeleton, driven by seeded
 * param and montage commands. Poses, root motion and events go into the trace.
 * ages_anim cooks the skeleton and the clips. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "ages/ages_anim.h"
#include "ages/ages_animgraph.h"
#include "scenarios.h"

#define BONES 16
#define FRAMES 31
#define INSTANCES 32
#define MAX_EVENTS 8

#define SKELETON_ID 1ull
#define WALK_ID 2ull
#define RUN_ID 3ull
#define SPACE_ID 4ull
#define MONTAGE_ID 5ull
#define GRAPH_ID 6ull

typedef struct blob {
    void* data;
    uint64_t size;
} blob;

typedef struct animgraph_state {
    blob skeleton, walk, run, space, montage, graph; /* cooked once */
    ages_animgraph_instance instances[INSTANCES];
    uint32_t lcg;
    ages_transform poses[INSTANCES * BONES];
    ages_transform root_motion[INSTANCES];
    ages_anim_event events[INSTANCES * MAX_EVENTS];
    uint32_t event_counts[INSTANCES];
} animgraph_state;

static uint32_t next_random(animgraph_state* s)
{
    s->lcg = s->lcg * 1664525u + 1013904223u;
    return s->lcg >> 8;
}

static float random_float(animgraph_state* s) { return (float)(next_random(s) % 10000u) / 10000.0f; }

static ages_result AGES_CALL blob_write(void* user, const void* data, uint64_t size)
{
    blob* b = (blob*)user;
    free(b->data);
    b->data = malloc((size_t)size);
    if (!b->data) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(b->data, data, (size_t)size);
    b->size = size;
    return AGES_OK;
}

/* A rotation about the axis (0.6, 0.8, 0). */
static ages_transform bone(float angle, ages_vec3 position)
{
    ages_transform t;
    memset(&t, 0, sizeof t);
    t.rot.x = 0.6f * sinf(angle * 0.5f);
    t.rot.y = 0.8f * sinf(angle * 0.5f);
    t.rot.w = cosf(angle * 0.5f);
    t.pos = position;
    t.scale.x = t.scale.y = t.scale.z = 1.0f;
    return t;
}

static ages_result cook_skeleton(animgraph_state* s, const ages_anim_api* anim, ages_plugin_ctx* ctx)
{
    static char names[BONES][4];
    static const char* name_ptrs[BONES];
    int32_t parents[BONES];
    ages_transform ref[BONES];
    for (int i = 0; i < BONES; ++i) {
        names[i][0] = 'b';
        names[i][1] = (char)('0' + i / 10);
        names[i][2] = (char)('0' + i % 10);
        names[i][3] = 0;
        name_ptrs[i] = names[i];
        parents[i] = i == 0 ? -1 : (i - 1) / 2;
        const ages_vec3 offset = {i ? 0.05f : 0.0f, i ? 0.02f * (float)(i % 3) : 0.0f, i ? 0.15f : 0.0f};
        ref[i] = bone(0.0f, offset);
    }
    ages_skeleton_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_SKELETON_DESC_VERSION;
    d.bone_count = BONES;
    d.parents = parents;
    d.names = name_ptrs;
    d.ref_local = ref;
    const ages_writer w = {&s->skeleton, blob_write};
    const ages_result r = anim->skeleton_cook(ctx, &d, &w);
    if (r < 0) return r;
    return anim->asset_register(ctx, SKELETON_ID, s->skeleton.data, s->skeleton.size, AGES_ASSET_REG_COPY);
}

static ages_result cook_clip(ages_cli_env* env, const ages_anim_api* anim, ages_plugin_ctx* ctx, float swing,
                             float distance, blob* out)
{
    ages_transform* data = (ages_transform*)malloc(sizeof(ages_transform) * FRAMES * BONES);
    if (!data) return AGES_ERR_OUT_OF_MEMORY;
    const ages_vec3 forward = env->space->forward;
    for (int f = 0; f < FRAMES; ++f) {
        const float u = (float)f / (float)(FRAMES - 1);
        for (int i = 0; i < BONES; ++i) {
            const ages_vec3 offset = {i ? 0.05f : 0.0f, i ? 0.02f * (float)(i % 3) : 0.0f, i ? 0.15f : 0.0f};
            ages_transform t = bone(swing * sinf(6.2831853f * u + 0.4f * (float)i), offset);
            if (i == 0) { /* the root walks forward */
                const ages_vec3 moved = {forward.x * distance * u, forward.y * distance * u,
                                         forward.z * distance * u};
                t = bone(0.0f, moved);
            }
            data[f * BONES + i] = t;
        }
    }
    ages_clip_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_CLIP_DESC_VERSION;
    d.frame_count = FRAMES;
    d.track_count = BONES;
    d.sample_rate = 30.0f;
    d.flags = AGES_CLIP_LOOPING;
    d.frames = data;
    d.root_motion_bone = 0;
    d.root_motion_mode = AGES_ROOT_MOTION_EXTRACT;
    const ages_writer w = {out, blob_write};
    const ages_result r = anim->clip_cook(ctx, SKELETON_ID, &d, &w);
    free(data);
    return r;
}

static ages_result cook_space(animgraph_state* s, const ages_animgraph_api* api, ages_plugin_ctx* ctx)
{
    const ages_blend_sample samples[2] = {{WALK_ID, 0.0f, 0.0f, 1.0f, 0}, {RUN_ID, 1.0f, 0.0f, 1.0f, 0}};
    ages_blend_space_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_BLEND_SPACE_DESC_VERSION;
    d.dimensions = 1;
    d.axis_x.max_value = 1.0f;
    d.axis_x.smoothing_time = 0.2f;
    d.weight_speed = 4.0f;
    d.sample_count = 2;
    d.samples = samples;
    const ages_writer w = {&s->space, blob_write};
    return api->blend_space_cook(ctx, SKELETON_ID, &d, &w);
}

static ages_result cook_montage(animgraph_state* s, const ages_animgraph_api* api, ages_plugin_ctx* ctx)
{
    const uint32_t slot = ages_name_id("upper");
    const ages_montage_segment segment = {RUN_ID, 0, 1, 0.0f, 0.0f, 1.0f, 1.0f};
    const ages_montage_section section = {ages_name_id("main"), 0.0f, -1, 0};
    ages_montage_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_MONTAGE_DESC_VERSION;
    d.slot_track_count = 1;
    d.segment_count = 1;
    d.section_count = 1;
    d.slot_name_ids = &slot;
    d.segments = &segment;
    d.sections = &section;
    d.blend_in_time = 0.15f;
    d.blend_out_time = 0.2f;
    d.blend_out_trigger_time = -1.0f;
    const ages_writer w = {&s->montage, blob_write};
    return api->montage_cook(ctx, SKELETON_ID, &d, &w);
}

/* walk, run -> machine(speed); machine + blend space(direction) -> slot -> out */
static ages_result cook_graph(animgraph_state* s, const ages_animgraph_api* api, ages_plugin_ctx* ctx)
{
    ages_ag_node nodes[7];
    memset(nodes, 0, sizeof nodes);
    for (int i = 0; i < 7; ++i)
        for (int p = 0; p < 4; ++p) nodes[i].params[p] = -1;
    nodes[0].kind = AGES_AG_NODE_CLIP;
    nodes[0].flags = AGES_AG_FLAG_LOOP;
    nodes[0].asset = WALK_ID;
    nodes[1] = nodes[0];
    nodes[1].asset = RUN_ID;
    nodes[2].kind = AGES_AG_NODE_STATE_MACHINE;
    nodes[3].kind = AGES_AG_NODE_BLEND_SPACE;
    nodes[3].flags = AGES_AG_FLAG_LOOP;
    nodes[3].asset = SPACE_ID;
    nodes[3].params[0] = 1;
    nodes[4].kind = AGES_AG_NODE_BLEND;
    nodes[4].input_count = 2;
    nodes[4].values[0] = 0.5f;
    nodes[5].kind = AGES_AG_NODE_SLOT;
    nodes[5].first_input = 2;
    nodes[5].input_count = 1;
    nodes[5].name_id = ages_name_id("upper");
    nodes[6].kind = AGES_AG_NODE_OUTPUT;
    nodes[6].first_input = 3;
    nodes[6].input_count = 1;
    const int32_t inputs[4] = {2, 3, 4, 5};

    const ages_ag_param params[2] = {{ages_name_id("speed"), AGES_AG_PARAM_FLOAT, 0.0f},
                                     {ages_name_id("direction"), AGES_AG_PARAM_FLOAT, 0.0f}};
    const ages_ag_machine machine = {ages_name_id("loco"), 0, 2, 0, 0, 0};
    const ages_ag_state states[2] = {{ages_name_id("walk"), 0, 0, 1, 0}, {ages_name_id("run"), 1, 1, 1, 0}};
    ages_ag_transition transitions[2];
    ages_ag_condition conditions[2];
    memset(transitions, 0, sizeof transitions);
    memset(conditions, 0, sizeof conditions);
    for (uint32_t i = 0; i < 2; ++i) {
        transitions[i].to_state = 1 - i;
        transitions[i].first_condition = i;
        transitions[i].condition_count = 1;
        transitions[i].duration = 0.25f;
        conditions[i].kind = AGES_AG_COND_PARAM;
        conditions[i].op = i == 0 ? AGES_AG_OP_GT : AGES_AG_OP_LT;
        conditions[i].value = 0.5f;
    }
    transitions[0].flags = AGES_AG_TRANSITION_INTERRUPTIBLE;

    ages_anim_graph_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_ANIM_GRAPH_DESC_VERSION;
    d.param_count = 2;
    d.node_count = 7;
    d.input_count = 4;
    d.machine_count = 1;
    d.state_count = 2;
    d.transition_count = 2;
    d.condition_count = 2;
    d.params = params;
    d.nodes = nodes;
    d.inputs = inputs;
    d.machines = &machine;
    d.states = states;
    d.transitions = transitions;
    d.conditions = conditions;
    const ages_writer w = {&s->graph, blob_write};
    ages_ag_diagnostic diags[4];
    uint32_t diag_count = 0;
    return api->graph_cook(ctx, SKELETON_ID, &d, &w, diags, 4, &diag_count);
}

static ages_result add(const ages_loader_binding* target, ages_asset_id id, const blob* b)
{
    const ages_animgraph_api* api = (const ages_animgraph_api*)target->api;
    return api->asset_register(target->ctx, id, b->data, b->size, AGES_ASSET_REG_COPY);
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    animgraph_state* s = (animgraph_state*)state;
    const ages_animgraph_api* api = (const ages_animgraph_api*)target->api;
    const int first = !s->skeleton.data;
    ages_result r;
    if (first) {
        ages_loader_plugin* plugin = 0;
        ages_loader_binding anim;
        r = ages_loader_find("anim", &plugin);
        if (r < 0) return r;
        r = ages_loader_get(plugin, &anim);
        if (r < 0) return r;
        const ages_anim_api* cooker = (const ages_anim_api*)anim.api;
        r = cook_skeleton(s, cooker, anim.ctx);
        if (r < 0) return r;
        r = cook_clip(env, cooker, anim.ctx, 0.3f, 1.2f, &s->walk);
        if (r < 0) return r;
        r = cook_clip(env, cooker, anim.ctx, 0.6f, 3.0f, &s->run);
        if (r < 0) return r;
    }
    r = add(target, SKELETON_ID, &s->skeleton);
    if (r < 0) return r;
    r = add(target, WALK_ID, &s->walk);
    if (r < 0) return r;
    r = add(target, RUN_ID, &s->run);
    if (r < 0) return r;
    /* Each cook needs the assets above it registered. */
    if (first) r = cook_space(s, api, target->ctx);
    if (r < 0) return r;
    r = add(target, SPACE_ID, &s->space);
    if (r < 0) return r;
    if (first) r = cook_montage(s, api, target->ctx);
    if (r < 0) return r;
    r = add(target, MONTAGE_ID, &s->montage);
    if (r < 0) return r;
    if (first) r = cook_graph(s, api, target->ctx);
    if (r < 0) return r;
    return add(target, GRAPH_ID, &s->graph);
}

static ages_result create_instance(ages_cli_env* env, animgraph_state* s, int i)
{
    const ages_animgraph_api* api = (const ages_animgraph_api*)env->system.api;
    ages_animgraph_instance_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_ANIMGRAPH_INSTANCE_DESC_VERSION;
    d.graph = GRAPH_ID;
    d.user_data = (uint64_t)i;
    return api->instance_create(env->system.ctx, &d, &s->instances[i]);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    animgraph_state* s = (animgraph_state*)state;
    s->lcg = 4242u;
    for (int i = 0; i < INSTANCES; ++i) {
        const ages_result r = create_instance(env, s, i);
        if (r < 0) return r;
    }
    return AGES_OK;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    animgraph_state* s = (animgraph_state*)state;
    const ages_animgraph_api* api = (const ages_animgraph_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    uint32_t failed = 0;
    ages_result r;

    ages_animgraph_param_cmd params[4];
    memset(params, 0, sizeof params);
    const uint32_t param_count = next_random(s) % 5u;
    for (uint32_t i = 0; i < param_count; ++i) {
        params[i].instance = s->instances[next_random(s) % INSTANCES];
        params[i].name_id = ages_name_id(next_random(s) % 2u ? "speed" : "direction");
        params[i].value = random_float(s);
    }
    r = api->set_params(ctx, params, param_count, &failed);
    if (r < 0) return r;
    if (failed) return AGES_ERR_INTERNAL; /* every command above is valid */

    if (next_random(s) % 4u == 0) {
        ages_animgraph_montage_cmd cmd;
        memset(&cmd, 0, sizeof cmd);
        cmd.instance = s->instances[next_random(s) % INSTANCES];
        cmd.montage = MONTAGE_ID;
        cmd.command = AGES_MONTAGE_CMD_PLAY;
        cmd.rate = 0.5f + random_float(s);
        cmd.blend_time = -1.0f;
        r = api->montage_commands(ctx, &cmd, 1, &failed);
        if (r < 0) return r;
    }

    uint32_t pose_offsets[INSTANCES];
    for (uint32_t i = 0; i < INSTANCES; ++i) pose_offsets[i] = i * BONES;
    memset(s->events, 0, sizeof s->events);
    ages_animgraph_frame f;
    memset(&f, 0, sizeof f);
    f.size = sizeof f;
    f.version = AGES_ANIMGRAPH_FRAME_VERSION;
    f.dt = 1.0f / 60.0f;
    f.instances = s->instances;
    f.instance_count = INSTANCES;
    f.poses = s->poses;
    f.pose_offsets = pose_offsets;
    f.root_motion = s->root_motion;
    f.events = s->events;
    f.event_counts = s->event_counts;
    f.max_events_per_instance = MAX_EVENTS;
    for (uint32_t begin = 0; begin < INSTANCES; begin += 7)
        api->evaluate_range(ctx, &f, begin, begin + 7 < INSTANCES ? begin + 7 : INSTANCES, 0);
    ages_cli_trace(env, s->poses, sizeof s->poses);
    ages_cli_trace(env, s->root_motion, sizeof s->root_motion);
    ages_cli_trace(env, s->event_counts, sizeof s->event_counts);
    ages_cli_trace(env, s->events, sizeof s->events);

    if (env->frame % 37 == 36) { /* handle reuse crosses swaps */
        const int i = (int)(next_random(s) % INSTANCES);
        r = api->instance_destroy(ctx, s->instances[i]);
        if (r < 0) return r;
        r = create_instance(env, s, i);
        if (r < 0) return r;
        ages_cli_trace(env, &s->instances[i].id, sizeof s->instances[i].id);
    }
    return AGES_OK;
}

static void teardown(ages_cli_env* env, void* state)
{
    animgraph_state* s = (animgraph_state*)state;
    (void)env;
    free(s->skeleton.data);
    free(s->walk.data);
    free(s->run.data);
    free(s->space.data);
    free(s->montage.data);
    free(s->graph.data);
}

/* ages_anim cooks the skeleton and clips (assets): load it beside animgraph. */
static const char* const companions[] = {"anim", 0};

const ages_cli_scenario ages_cli_scenario_animgraph = {
    "animgraph", companions, sizeof(animgraph_state), assets, setup, frame, teardown,
};
