/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* 32 instances of the M1 sample graphs, mixed into one buffer with calls of odd
 * sizes, under a stream of commands, live graph updates, resets and instances
 * being destroyed and made again. Everything heard and reported goes in the trace. */
#include <string.h>

#include "ages/ages_audiograph.h"
#include "scenarios.h"
#include "scenarios_audiograph_graphs.h"

#define VOICES 32
#define MAX_CALL 4096
#define EVENTS 32
#define CLICK_FRAMES 2400

enum { SYNTH_PAD, FOOTSTEPS, DRONE, GRAPHS };

typedef struct ag_state {
    ages_ag_instance ids[VOICES];
    uint32_t lcg;    /* host-side randomness */
    uint32_t _pad0;
    uint64_t frames; /* rendered so far */
    float out[MAX_CALL * 2];
    ages_ag_event events[VOICES * EVENTS];
} ag_state;

static uint32_t roll(ag_state* s, uint32_t n)
{
    s->lcg = s->lcg * 1664525u + 1013904223u;
    return (s->lcg >> 16) % n;
}

static ages_result register_graph(const ages_ag_api* api, ages_plugin_ctx* ctx, uint32_t graph, uint32_t flags)
{
    const uint8_t* bytes[GRAPHS] = {k_synth_pad_graph, k_footsteps_graph, k_drone_graph};
    const uint32_t sizes[GRAPHS] = {sizeof k_synth_pad_graph, sizeof k_footsteps_graph, sizeof k_drone_graph};
    ages_cview blob;
    memset(&blob, 0, sizeof blob);
    blob.data = bytes[graph];
    blob.count = sizes[graph];
    blob.stride = 1;
    return api->graph_register(ctx, graph + 1, blob, flags);
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    const ages_ag_api* api = (const ages_ag_api*)target->api;
    float click[CLICK_FRAMES];
    ages_ag_buffer_desc d;
    uint32_t seed = 12345u, g;
    int32_t n;
    ages_result r;
    (void)env;
    (void)state;
    for (n = 0; n < CLICK_FRAMES; ++n) { /* the footsteps' click, from integers */
        seed = seed * 1103515245u + 12345u;
        const int32_t v = (int32_t)((seed >> 16) & 0x7FFF) - 16384;
        const int64_t w = CLICK_FRAMES - n;
        click[n] = (float)(int32_t)((int64_t)v * w * w / 5760000) / 32768.0f;
    }
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = 1;
    d.frames = click;
    d.frame_count = CLICK_FRAMES;
    d.channels = 1;
    d.sample_rate = 48000;
    d.format = AGES_AG_PCM_F32;
    r = api->buffer_register(target->ctx, 1, &d); /* copied */
    for (g = 0; r >= 0 && g < GRAPHS; ++g) r = register_graph(api, target->ctx, g, 0);
    return r;
}

static ages_result create(ages_cli_env* env, ag_state* s, uint32_t voice)
{
    const ages_ag_api* api = (const ages_ag_api*)env->system.api;
    ages_ag_instance_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_AG_INSTANCE_DESC_VERSION;
    d.graph_id = voice % GRAPHS + 1;
    d.sample_rate = 48000;
    d.flags = AGES_AG_INSTANCE_PLAY;
    d.seed = 1 + roll(s, 65535);
    return api->instance_create(env->system.ctx, &d, &s->ids[voice]);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    ag_state* s = (ag_state*)state;
    uint32_t v;
    s->lcg = 4321u;
    for (v = 0; v < VOICES; ++v) {
        const ages_result r = create(env, s, v);
        if (r < 0) return r;
    }
    return AGES_OK;
}

static ages_result script(ages_cli_env* env, ag_state* s)
{
    const ages_ag_api* api = (const ages_ag_api*)env->system.api;
    const uint32_t voice = roll(s, VOICES), graph = voice % GRAPHS;
    ages_ag_command c;
    ages_result r;
    memset(&c, 0, sizeof c);
    c.instance = s->ids[voice];
    c.at_frame = s->frames + roll(s, 3000);
    if (graph != FOOTSTEPS && roll(s, 3) != 0) { /* input 1 = Cutoff */
        const float hz = 200.0f + (float)roll(s, 8000);
        uint32_t bits;
        memcpy(&bits, &hz, 4);
        c.kind = AGES_AG_CMD_SET;
        c.index = 1;
        c.type = AGES_AG_TYPE_FLOAT;
        c.bits = bits;
    } else if (roll(s, 4) == 0) {
        c.kind = AGES_AG_CMD_RESET;
    } else {
        c.kind = AGES_AG_CMD_TRIGGER; /* input 0 = Play */
    }
    r = api->instance_post(env->system.ctx, &c, 1);
    if (r < 0 && r != AGES_ERR_BUFFER_TOO_SMALL) return r;

    if (env->frame % 97 == 96) {
        const uint32_t again = roll(s, VOICES);
        r = api->instance_destroy(env->system.ctx, s->ids[again]);
        if (r >= 0) r = create(env, s, again);
        if (r < 0) return r;
        ages_cli_trace(env, &s->ids[again].id, sizeof s->ids[again].id);
    }
    if (env->frame % 211 == 105) { /* a live update: every node keeps its state */
        r = register_graph(api, env->system.ctx, roll(s, GRAPHS), AGES_AG_REGISTER_LIVE_UPDATE);
        if (r < 0) return r;
    }
    return api->collect(env->system.ctx, 0);
}

static ages_result frame(ages_cli_env* env, void* state)
{
    static const uint32_t kSizes[4] = {37, 480, 1000, MAX_CALL};
    ag_state* s = (ag_state*)state;
    const ages_ag_api* api = (const ages_ag_api*)env->system.api;
    const uint32_t frames = kSizes[env->frame % 4];
    ages_ag_render_item items[VOICES];
    ages_ag_render_packet packet;
    uint32_t v;
    ages_result r = script(env, s);
    if (r < 0) return r;

    memset(s->out, 0, sizeof(float) * frames * 2);
    memset(items, 0, sizeof items);
    for (v = 0; v < VOICES; ++v) {
        items[v].instance = s->ids[v];
        items[v].out = s->out;
        items[v].out_channels = 2;
        items[v].flags = AGES_AG_RENDER_MIX | (v == 0 ? AGES_AG_RENDER_METER : 0);
    }
    memset(&packet, 0, sizeof packet);
    packet.size = sizeof packet;
    packet.version = AGES_AG_RENDER_PACKET_VERSION;
    packet.items = items;
    packet.events = s->events;
    packet.item_count = VOICES;
    packet.frames = frames;
    packet.events_per_item = EVENTS;
    r = api->render_range(env->system.ctx, &packet, 0, VOICES);
    if (r < 0) return r;
    s->frames += frames;

    ages_cli_trace(env, s->out, sizeof(float) * frames * 2);
    for (v = 0; v < VOICES; ++v) {
        const uint32_t count = items[v].event_count < EVENTS ? items[v].event_count : EVENTS;
        ages_cli_trace(env, &items[v].status, sizeof items[v].status);
        ages_cli_trace(env, &items[v].frames_written, sizeof items[v].frames_written);
        ages_cli_trace(env, &items[v].event_count, sizeof items[v].event_count);
        ages_cli_trace(env, s->events + (size_t)v * EVENTS, sizeof(ages_ag_event) * count);
    }
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_audiograph = {
    "audiograph", 0, sizeof(ag_state), assets, setup, frame, 0,
};
