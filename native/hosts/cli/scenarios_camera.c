/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Cameras as a host drives them: two views, a chasing context and a second one,
 * rig switches with a blend (some interrupted half way), next-frame and
 * same-frame sweeps against walls that come and go, look input, shakes and a
 * world shake source. Poses, events, queries and the blend stacks are folded
 * into the trace.
 *
 * `ages_host_cli run camera --frames 600` prints the hash after frame 599. No
 * golden value is recorded yet: put it here after the first verified run. */
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ages/ages_camera.h"
#include "scenarios.h"

#define CAMERA_GOLDEN 0x5e551f0397be2c38ull
#define CAMERA_GOLDEN_FRAME 599u
#define CAMERA_ASSET 0x43414Dull
#define CAMERA_VIEWS 2u
#define CAMERA_DT (1.0f / 60.0f)

#define TRY(call)                    \
    do {                             \
        const ages_result r_ = call; \
        if (r_ < 0) return r_;       \
    } while (0)

typedef struct camera_host {
    ages_camera_view views[CAMERA_VIEWS];
    ages_camera_context contexts[CAMERA_VIEWS];
    ages_camera_source source;
    /* Next-frame sweeps answered at the start of the following frame. */
    ages_camera_query_result pending[CAMERA_VIEWS * AGES_CAMERA_MAX_QUERIES];
    uint32_t pending_count;
} camera_host;

typedef struct camera_blob {
    unsigned char bytes[16384];
    uint64_t size;
} camera_blob;

static ages_result AGES_CALL blob_write(void* user, const void* data, uint64_t size)
{
    camera_blob* blob = (camera_blob*)user;
    if (size > sizeof(blob->bytes) - blob->size) return AGES_ERR_IO;
    memcpy(blob->bytes + blob->size, data, (size_t)size);
    blob->size += size;
    return AGES_OK;
}

/* Scene metres (right, up, forward) -> host units. */
static ages_vec3 scene_point(const ages_space* s, double right, double up, double forward)
{
    const double k = 1.0 / (double)s->meters_per_unit;
    ages_vec3 v;
    v.x = (float)((right * s->right.x + up * s->up.x + forward * s->forward.x) * k);
    v.y = (float)((right * s->right.y + up * s->up.y + forward * s->forward.y) * k);
    v.z = (float)((right * s->right.z + up * s->up.z + forward * s->forward.z) * k);
    return v;
}

/* Rigs "near" and "far" (main), "wall" (global, same frame). A context tagged
 * "far" gets "far"; the shared transition is a 0.8 s smooth blend. */
static ages_result cook_and_register(ages_cli_env* env, const ages_loader_binding* target)
{
    const ages_camera_api* api = (const ages_camera_api*)target->api;
    const float m = 1.0f / env->space->meters_per_unit;

    ages_camera_node nodes[5];
    memset(nodes, 0, sizeof(nodes));
    /* near: look input, boom arm 3 m, next-frame sweep */
    nodes[0].type = AGES_CAMERA_NODE_INPUT_ROTATE;
    nodes[0].p[0] = 3.0f;
    nodes[0].p[1] = 2.0f;
    nodes[0].p[2] = -1.2f;
    nodes[0].p[3] = 1.2f;
    nodes[1].type = AGES_CAMERA_NODE_BOOM_ARM;
    nodes[1].p[1] = 0.3f * m;
    nodes[1].p[2] = -3.0f * m;
    nodes[2].type = AGES_CAMERA_NODE_COLLISION_PUSH;
    nodes[2].p[0] = 0.15f * m;
    nodes[2].query_mask = 1;
    /* far: boom arm 6 m */
    nodes[3] = nodes[1];
    nodes[3].p[2] = -6.0f * m;
    /* wall: same-frame sweep on the blended pose */
    nodes[4] = nodes[2];
    nodes[4].flags = AGES_CAMERA_COLLISION_SAME_FRAME;

    ages_camera_rig rigs[3];
    memset(rigs, 0, sizeof(rigs));
    rigs[0].name = ages_name_id("near");
    rigs[0].layer = AGES_CAMERA_LAYER_MAIN;
    rigs[0].first_node = 0;
    rigs[0].node_count = 3;
    rigs[1].name = ages_name_id("far");
    rigs[1].layer = AGES_CAMERA_LAYER_MAIN;
    rigs[1].first_node = 3;
    rigs[1].node_count = 1;
    rigs[2].name = ages_name_id("wall");
    rigs[2].layer = AGES_CAMERA_LAYER_GLOBAL;
    rigs[2].first_node = 4;
    rigs[2].node_count = 1;

    ages_camera_transition transition;
    memset(&transition, 0, sizeof(transition));
    transition.blend.type = AGES_CAMERA_BLEND_SMOOTH;
    transition.blend.duration = 0.8f;

    ages_camera_shake_desc shakes[2];
    memset(shakes, 0, sizeof(shakes));
    shakes[0].name = ages_name_id("bump");
    shakes[0].oscillator_count = 1;
    shakes[0].play_space = AGES_CAMERA_PLAY_CAMERA_LOCAL;
    shakes[0].duration = 0.5f;
    shakes[0].blend_in = 0.05f;
    shakes[0].blend_out = 0.2f;
    shakes[1].name = ages_name_id("rumble"); /* until stopped */
    shakes[1].first_oscillator = 1;
    shakes[1].oscillator_count = 1;
    shakes[1].play_space = AGES_CAMERA_PLAY_WORLD;

    ages_camera_oscillator oscillators[2];
    memset(oscillators, 0, sizeof(oscillators));
    oscillators[0].channel = AGES_CAMERA_CHANNEL_PITCH;
    oscillators[0].kind = AGES_CAMERA_OSC_WAVE;
    oscillators[0].amplitude = 0.03f;
    oscillators[0].frequency = 9.0f;
    oscillators[0].initial_offset = AGES_CAMERA_OSC_START_RANDOM;
    oscillators[1].channel = AGES_CAMERA_CHANNEL_UP;
    oscillators[1].kind = AGES_CAMERA_OSC_PERLIN;
    oscillators[1].amplitude = 0.1f * m;
    oscillators[1].frequency = 3.0f;

    ages_camera_rule rule;
    memset(&rule, 0, sizeof(rule));
    rule.required_tag = ages_name_id("far");
    rule.rig = ages_name_id("far");

    ages_camera_set_desc desc;
    memset(&desc, 0, sizeof(desc));
    desc.size = sizeof(desc);
    desc.version = AGES_CAMERA_SET_DESC_VERSION;
    desc.rigs = rigs;
    desc.nodes = nodes;
    desc.transitions = &transition;
    desc.shakes = shakes;
    desc.oscillators = oscillators;
    desc.rules = &rule;
    desc.rig_count = 3;
    desc.node_count = 5;
    desc.transition_count = 1;
    desc.shake_count = 2;
    desc.oscillator_count = 2;
    desc.rule_count = 1;
    desc.shared_transition_count = 1;
    desc.default_rig = ages_name_id("near");

    camera_blob blob;
    blob.size = 0;
    ages_writer writer;
    writer.user = &blob;
    writer.write = blob_write;
    TRY(api->set_cook(target->ctx, &desc, &writer));
    ages_cview view;
    memset(&view, 0, sizeof(view));
    view.data = blob.bytes;
    view.count = blob.size;
    view.stride = 1;
    return api->asset_register(target->ctx, CAMERA_ASSET, view);
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    (void)state;
    return cook_and_register(env, target);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    camera_host* h = (camera_host*)state;
    const ages_camera_api* api = (const ages_camera_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;

    for (uint32_t i = 0; i < CAMERA_VIEWS; ++i) {
        ages_camera_view_desc vd;
        memset(&vd, 0, sizeof(vd));
        vd.size = sizeof(vd);
        vd.version = AGES_CAMERA_VIEW_DESC_VERSION;
        vd.aspect = 16.0f / 9.0f;
        vd.seed = 17u + i;
        TRY(api->view_create(ctx, &vd, &h->views[i]));

        ages_camera_context_desc cd;
        memset(&cd, 0, sizeof(cd));
        cd.size = sizeof(cd);
        cd.version = AGES_CAMERA_CONTEXT_DESC_VERSION;
        cd.asset_id = CAMERA_ASSET;
        cd.view = h->views[i];
        TRY(api->context_create(ctx, &cd, &h->contexts[i]));
    }

    ages_camera_source_desc sd;
    memset(&sd, 0, sizeof(sd));
    sd.size = sizeof(sd);
    sd.version = AGES_CAMERA_SOURCE_DESC_VERSION;
    sd.asset_id = CAMERA_ASSET;
    sd.shake = ages_name_id("rumble");
    sd.inner_radius = 3.0f / env->space->meters_per_unit;
    sd.outer_radius = 15.0f / env->space->meters_per_unit;
    sd.attenuation = AGES_CAMERA_ATTENUATION_QUADRATIC;
    sd.position = scene_point(env->space, 0.0, 0.0, 10.0);
    sd.scale = 1.0f;
    return api->source_create(ctx, &sd, &h->source);
}

/* Walls come and go; each sweep is blocked at a fraction that depends only on the
 * frame and its view. */
static void answer(const ages_camera_query* q, uint32_t frame, ages_camera_query_result* r)
{
    const uint32_t phase = (frame + 37u * (uint32_t)(q->view.id & 3u)) % 200u;
    memset(r, 0, sizeof(*r));
    r->id = q->id;
    if (phase < 60u) {
        r->fraction = 0.3f + 0.01f * (float)phase;
        r->flags = AGES_CAMERA_RESULT_HIT;
    }
}

static ages_result frame_step(ages_cli_env* env, void* state)
{
    camera_host* h = (camera_host*)state;
    const ages_camera_api* api = (const ages_camera_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const uint32_t frame = env->frame;

    if (h->pending_count) TRY(api->queries_submit(ctx, h->pending, h->pending_count));
    h->pending_count = 0;

    ages_camera_context_input inputs[CAMERA_VIEWS];
    memset(inputs, 0, sizeof(inputs));
    for (uint32_t i = 0; i < CAMERA_VIEWS; ++i) {
        const double t = (double)frame * (double)CAMERA_DT + (double)i;
        inputs[i].context = h->contexts[i];
        inputs[i].pivot.rot.w = 1.0f;
        inputs[i].pivot.pos = scene_point(env->space, 4.0 * sin(0.7 * t) + 8.0 * (double)i, 1.5, 3.0 * t);
        inputs[i].pivot.scale.x = inputs[i].pivot.scale.y = inputs[i].pivot.scale.z = 1.0f;
        inputs[i].velocity = scene_point(env->space, 2.8 * cos(0.7 * t), 0.0, 3.0);
        /* The second window ends before its 0.8 s blend has finished. */
        const uint32_t phase = (frame + 11u * i) % 300u;
        if ((phase >= 60u && phase < 150u) || (phase >= 200u && phase < 220u)) {
            inputs[i].tag_count = 1;
            inputs[i].tags[0] = ages_name_id("far");
        }
        if (frame == 400u) inputs[i].flags = AGES_CAMERA_CONTEXT_CUT;
    }
    TRY(api->contexts_update(ctx, inputs, CAMERA_VIEWS));

    ages_camera_variable_write look;
    memset(&look, 0, sizeof(look));
    look.view = h->views[0];
    look.variable = ages_name_id(AGES_CAMERA_VARNAME_LOOK_INPUT);
    look.type = AGES_CAMERA_VAR_VEC2;
    look.value[0] = (float)(0.5 * sin(0.02 * (double)frame));
    look.value[1] = (float)(0.25 * sin(0.031 * (double)frame));
    TRY(api->variables_write(ctx, &look, 1));

    ages_camera_source_update moved;
    memset(&moved, 0, sizeof(moved));
    moved.source = h->source;
    moved.position = scene_point(env->space, 6.0 * sin(0.01 * (double)frame), 0.0, 10.0 + 2.0 * (double)frame / 60.0);
    moved.scale = 1.0f;
    TRY(api->sources_update(ctx, &moved, 1));

    if (frame % 90u == 30u) {
        ages_camera_shake_params params;
        memset(&params, 0, sizeof(params));
        params.size = sizeof(params);
        params.version = AGES_CAMERA_SHAKE_PARAMS_VERSION;
        params.asset_id = CAMERA_ASSET;
        params.shake = ages_name_id("bump");
        params.scale = 1.0f;
        params.play_space = -1;
        ages_camera_shake shake;
        TRY(api->shake_start(ctx, h->views[(frame / 90u) % CAMERA_VIEWS], &params, &shake));
    }

    ages_camera_frame_view views[CAMERA_VIEWS];
    memset(views, 0, sizeof(views));
    for (uint32_t i = 0; i < CAMERA_VIEWS; ++i) {
        views[i].view = h->views[i];
        views[i].aspect = 16.0f / 9.0f;
    }
    TRY(api->frame_begin(ctx, CAMERA_DT, views, CAMERA_VIEWS));
    TRY(api->evaluate_range(ctx, 0, CAMERA_VIEWS));

    ages_camera_query queries[CAMERA_VIEWS * AGES_CAMERA_MAX_QUERIES];
    ages_camera_query_result results[CAMERA_VIEWS * AGES_CAMERA_MAX_QUERIES];
    uint32_t count = 0;
    TRY(api->queries_read(ctx, AGES_CAMERA_QUERY_SAME_FRAME, queries, CAMERA_VIEWS * AGES_CAMERA_MAX_QUERIES, &count));
    for (uint32_t i = 0; i < count; ++i) {
        ages_cli_trace(env, &queries[i], sizeof(queries[i]));
        answer(&queries[i], frame, &results[i]);
    }
    if (count) TRY(api->queries_submit(ctx, results, count));
    TRY(api->resolve_range(ctx, 0, CAMERA_VIEWS));

    ages_camera_pose poses[CAMERA_VIEWS];
    ages_camera_event events[CAMERA_VIEWS * AGES_CAMERA_MAX_EVENTS];
    uint32_t event_count = 0;
    TRY(api->frame_end(ctx, poses, CAMERA_VIEWS, events, CAMERA_VIEWS * AGES_CAMERA_MAX_EVENTS, &event_count));
    ages_cli_trace(env, poses, sizeof(poses));
    ages_cli_trace(env, events, (uint64_t)event_count * sizeof(events[0]));

    TRY(api->queries_read(ctx, AGES_CAMERA_QUERY_NEXT_FRAME, queries, CAMERA_VIEWS * AGES_CAMERA_MAX_QUERIES, &count));
    for (uint32_t i = 0; i < count; ++i) {
        ages_cli_trace(env, &queries[i], sizeof(queries[i]));
        answer(&queries[i], frame, &h->pending[i]);
    }
    h->pending_count = count;

    if (frame % 16u == 0) {
        ages_camera_debug_entry entries[32];
        for (uint32_t i = 0; i < CAMERA_VIEWS; ++i) {
            uint32_t n = 0;
            TRY(api->debug_stack(ctx, h->views[i], entries, 32, &n));
            ages_cli_trace(env, entries, (uint64_t)n * sizeof(entries[0]));
        }
    }

    if (frame == CAMERA_GOLDEN_FRAME) {
        printf("camera: observation hash after frame %u: %016" PRIx64 " (golden %016" PRIx64 ")\n", frame, env->trace,
               (uint64_t)CAMERA_GOLDEN);
#if defined(__linux__) && defined(__x86_64__)
        /* Other platforms' maths libraries may differ in the last bit. */
        if (CAMERA_GOLDEN != 0 && env->trace != CAMERA_GOLDEN) return AGES_ERR_STATE;
#endif
    }
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_camera = {
    "camera", 0, sizeof(camera_host), assets, setup, frame_step, 0,
};
