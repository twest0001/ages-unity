/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* A small recorded world: 32 movers with churn and events, into a FILE_OPS recorder whose
 * write operations are drained every few frames and folded into the trace, so a run with
 * swaps must write the same file bytes as one without. */
#include "ages/ages_replay.h"
#include "scenarios.h"

#include <stdio.h>
#include <stdlib.h>

#define MOVERS 32

typedef struct replay_state {
    ages_replay_recorder rec;
    uint64_t keys[MOVERS];
    uint32_t slots[MOVERS];
    float x[MOVERS];
    uint64_t next_key, file_bytes;
} replay_state;

static ages_result drain(ages_cli_env* env, replay_state* s)
{
    const ages_replay_api* api = (const ages_replay_api*)env->system.api;
    uint32_t n = 0;
    ages_result r = api->drain_ops(env->system.ctx, s->rec, 0, 0, &n);
    if (!n) return r;
    ages_replay_write_op* ops = (ages_replay_write_op*)calloc(n, sizeof *ops);
    if (!ops) return AGES_ERR_OUT_OF_MEMORY;
    r = api->drain_ops(env->system.ctx, s->rec, ops, n, &n);
    for (uint32_t i = 0; r >= 0 && i < n; ++i) {
        ages_cli_trace(env, &ops[i].kind, sizeof ops[i].kind);
        ages_cli_trace(env, &ops[i].offset, sizeof ops[i].offset);
        ages_cli_trace(env, ops[i].data, ops[i].size);
        if (ops[i].offset + ops[i].size > s->file_bytes) s->file_bytes = ops[i].offset + ops[i].size;
    }
    free(ops);
    return r;
}

static ages_result spawn(ages_cli_env* env, replay_state* s, uint32_t i)
{
    const ages_replay_api* api = (const ages_replay_api*)env->system.api;
    ages_replay_spawn item = {0, 0, 0, 0};
    item.key = s->keys[i] = ++s->next_key;
    s->x[i] = (float)i;
    return api->spawn(env->system.ctx, s->rec, &item, 1, &s->slots[i]);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    replay_state* s = (replay_state*)state;
    const ages_replay_api* api = (const ages_replay_api*)env->system.api;
    ages_replay_recorder_desc d = {0};
    d.size = sizeof d;
    d.version = AGES_REPLAY_RECORDER_DESC_VERSION;
    d.storage = AGES_REPLAY_STORAGE_FILE_OPS;
    d.flags = AGES_REPLAY_RECF_DELTA_KEYFRAMES;
    d.keyframe_interval_s = 2.0;
    d.tick_rate = 30;
    d.friendly_name = "cli";
    ages_result r = api->create_recorder(env->system.ctx, &d, &s->rec);
    if (r < 0) return r;
    ages_replay_channel_desc channel = {0};
    channel.name_id = 1;
    channel.kind = AGES_REPLAY_CHANNEL_TRANSFORM;
    channel.size = sizeof(ages_transform);
    channel.interp = AGES_REPLAY_INTERP_TRANSFORM;
    const ages_replay_class_desc cls = {sizeof cls, 1, 1, "mover", &channel, 1, 0};
    uint32_t index = 0;
    return api->register_class(env->system.ctx, s->rec, &cls, &index);
}

static ages_result frame(ages_cli_env* env, void* state)
{
    replay_state* s = (replay_state*)state;
    const ages_replay_api* api = (const ages_replay_api*)env->system.api;
    ages_result r = api->begin_frame(env->system.ctx, s->rec, env->frame / 30.0, env->frame);
    if (r < 0) return r;
    for (uint32_t i = 0; env->frame == 0 && i < MOVERS && r >= 0; ++i) r = spawn(env, s, i);
    if (r >= 0 && env->frame && env->frame % 10 == 0) { /* one mover is replaced */
        const uint32_t i = env->frame / 10 % MOVERS;
        ages_replay_event e = {0, 0, 1, 0, 0, 0};
        e.key = s->keys[i];
        r = api->add_events(env->system.ctx, s->rec, &e, 1);
        if (r >= 0) r = api->despawn(env->system.ctx, s->rec, &s->keys[i], 1);
        if (r >= 0) r = spawn(env, s, i);
    }
    if (r < 0) return r;

    ages_transform tr[MOVERS] = {0};
    for (uint32_t i = 0; i < MOVERS; ++i) {
        s->x[i] += 0.125f * (float)(i % 5);
        tr[i].pos.x = s->x[i];
        tr[i].rot.w = 1;
        tr[i].scale.x = tr[i].scale.y = tr[i].scale.z = 1;
    }
    ages_replay_channel_write w = {0};
    w.slots = s->slots;
    w.values.data = tr;
    w.values.count = MOVERS;
    w.values.stride = sizeof tr[0];
    r = api->write_channel(env->system.ctx, s->rec, &w);
    uint32_t jobs = 0;
    if (r >= 0) r = api->end_frame(env->system.ctx, s->rec, AGES_REPLAY_ENDF_INLINE, &jobs);
    if (r >= 0 && env->frame % 5 == 4) r = drain(env, s);
    return r;
}

static void teardown(ages_cli_env* env, void* state)
{
    replay_state* s = (replay_state*)state;
    const ages_replay_api* api = (const ages_replay_api*)env->system.api;
    if (!s->rec.id) return;
    if (api->finalize(env->system.ctx, s->rec) >= 0 && drain(env, s) >= 0)
        printf("replay: %llu keys, %llu file bytes\n", (unsigned long long)s->next_key,
               (unsigned long long)s->file_bytes);
    api->destroy_recorder(env->system.ctx, s->rec);
}

const ages_cli_scenario ages_cli_scenario_replay = {
    "replay", 0, sizeof(replay_state), 0, setup, frame, teardown,
};
