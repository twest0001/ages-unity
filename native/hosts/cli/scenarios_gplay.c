/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Gameplay support in ages_host_cli: condition states with persistent and
 * cached values and a copy batch, kept across swaps; then the targeting and
 * interaction parts. */
#include <string.h>

#include "scenarios_gplay.h"
#include "systems/gplay/cli/gplay_assets.h"

#define MIXED_STATES 64u
#define CACHED_STATES 8u
#define STATES (MIXED_STATES + CACHED_STATES)
#define ASSET_MIXED 1u
#define ASSET_CACHED 2u
#define ASSET_BATCH 3u

typedef struct source_block {
    float f;
    int32_t i;
} source_block;
typedef struct target_block {
    int32_t i;
    int32_t pad;
    double d;
} target_block;

typedef struct gplay_state {
    /* First, so both stay 16-byte aligned. */
    uint64_t align_target[GPLAY_PART_STATE_BYTES / 8u];
    uint64_t align_interact[GPLAY_PART_STATE_BYTES / 8u];
    ages_gplay_world world;
    ages_gplay_cond_state states[STATES];
} gplay_state;

static const ages_gplay_api* api_of(const ages_loader_binding* b) { return (const ages_gplay_api*)b->api; }

static ages_result add(const ages_loader_binding* target, uint64_t id, const void* blob, uint32_t size)
{
    if (!size) return AGES_ERR_INTERNAL;
    const ages_cview view = {blob, size, 1, 0};
    return api_of(target)->asset_register(target->ctx, id, view);
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    gplay_state* s = (gplay_state*)state;
    uint32_t blob[128];
    ages_result r = add(target, ASSET_MIXED, blob, gplay_cli_cond_mixed(blob, sizeof blob));
    if (r >= 0) r = add(target, ASSET_CACHED, blob, gplay_cli_cond_cached(blob, sizeof blob));
    if (r >= 0) r = add(target, ASSET_BATCH, blob, gplay_cli_copy_batch(blob, sizeof blob));
    const ages_gplay_world none = {0};
    if (r >= 0) r = gplay_scenario_target(env, target, none, GPLAY_PART_ASSETS, s->align_target);
    if (r >= 0) r = gplay_scenario_interact(env, target, none, GPLAY_PART_ASSETS, s->align_interact);
    return r;
}

static ages_result write_level(const ages_loader_binding* system, ages_gplay_world world,
                               ages_gplay_cond_state state, int32_t level)
{
    ages_gplay_cond_write w;
    memset(&w, 0, sizeof w);
    w.state = state;
    w.slot = 0;
    w.value.type = AGES_GPLAY_VALUE_I32;
    memcpy(w.value.words, &level, 4);
    return api_of(system)->cond_write(system->ctx, world, &w, 1);
}

static ages_result make_state(ages_cli_env* env, gplay_state* s, uint32_t i)
{
    const ages_gplay_api* api = api_of(&env->system);
    ages_plugin_ctx* ctx = env->system.ctx;
    ages_result r = api->cond_state_create(ctx, s->world, i < MIXED_STATES ? ASSET_MIXED : ASSET_CACHED, i,
                                           &s->states[i]);
    if (r >= 0) r = write_level(&env->system, s->world, s->states[i], (int32_t)(i % 4u));
    if (r >= 0) r = api->cond_activate(ctx, s->world, s->states[i]);
    return r;
}

static ages_result setup(ages_cli_env* env, void* state)
{
    gplay_state* s = (gplay_state*)state;
    const ages_gplay_world_desc desc = {sizeof desc, AGES_GPLAY_WORLD_DESC_VERSION, STATES, 0, 0, 0};
    ages_result r = api_of(&env->system)->world_create(env->system.ctx, &desc, &s->world);
    for (uint32_t i = 0; r >= 0 && i < STATES; ++i) r = make_state(env, s, i);
    if (r >= 0) r = gplay_scenario_target(env, &env->system, s->world, GPLAY_PART_SETUP, s->align_target);
    if (r >= 0) r = gplay_scenario_interact(env, &env->system, s->world, GPLAY_PART_SETUP, s->align_interact);
    return r;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    gplay_state* s = (gplay_state*)state;
    const ages_gplay_api* api = api_of(&env->system);
    ages_plugin_ctx* ctx = env->system.ctx;
    ages_result r = AGES_OK;

    if (env->frame % 7u == 3u) {
        const uint32_t i = (env->frame * 13u) % STATES;
        r = write_level(&env->system, s->world, s->states[i], (int32_t)(env->frame % 5u));
        if (r < 0) return r;
    }
    if (env->frame % 53u == 11u) { /* a slot of the handle table is reused */
        const uint32_t i = env->frame % STATES;
        r = api->cond_state_destroy(ctx, s->world, s->states[i]);
        if (r >= 0) r = make_state(env, s, i);
        if (r < 0) return r;
        ages_cli_trace(env, &s->states[i].id, sizeof s->states[i].id);
    }

    /* Dynamic values: distance and ready, per item. The cached query ignores them. */
    ages_gplay_value values[STATES * 2u];
    memset(values, 0, sizeof values);
    for (uint32_t i = 0; i < STATES; ++i) {
        const int32_t distance = (int32_t)((i + env->frame) % 3u);
        values[i * 2u].type = AGES_GPLAY_VALUE_I32;
        memcpy(values[i * 2u].words, &distance, 4);
        values[i * 2u + 1u].type = AGES_GPLAY_VALUE_BOOL;
        values[i * 2u + 1u].words[0] = (i + env->frame / 5u) % 2u;
    }
    int32_t results[STATES];
    const ages_cview states_view = {s->states, STATES, sizeof s->states[0], 0};
    const ages_cview values_view = {values, STATES * 2u, sizeof values[0], 0};
    const ages_view results_view = {results, STATES, sizeof results[0], 0};
    r = api->cond_eval_range(ctx, s->world, &states_view, &values_view, 2, 0, STATES / 2u, &results_view);
    if (r >= 0)
        r = api->cond_eval_range(ctx, s->world, &states_view, &values_view, 2, STATES / 2u, STATES, &results_view);
    if (r < 0) return r;
    ages_cli_trace(env, results, sizeof results);

    source_block source[4];
    target_block target[4];
    ages_gplay_bind_block blocks[4 * 2];
    memset(target, 0, sizeof target);
    for (uint32_t i = 0; i < 4u; ++i) {
        source[i].f = ((float)env->frame - 100.0f) * 0.75f * (float)(i + 1u);
        source[i].i = (int32_t)(env->frame * (i + 1u));
        blocks[i * 2u].data = &source[i];
        blocks[i * 2u].size = sizeof source[i];
        blocks[i * 2u + 1u].data = &target[i];
        blocks[i * 2u + 1u].size = sizeof target[i];
    }
    const ages_cview blocks_view = {blocks, 8, sizeof blocks[0], 0};
    r = api->bind_copy_range(ctx, ASSET_BATCH, &blocks_view, 0, 4);
    if (r < 0) return r;
    ages_cli_trace(env, target, sizeof target);

    r = gplay_scenario_target(env, &env->system, s->world, GPLAY_PART_FRAME, s->align_target);
    if (r >= 0) r = gplay_scenario_interact(env, &env->system, s->world, GPLAY_PART_FRAME, s->align_interact);
    return r;
}

/* B and C add "sobj" and "hsm" here when their parts load those libraries. */
const ages_cli_scenario ages_cli_scenario_gplay = {
    "gplay", 0, sizeof(gplay_state), assets, setup, frame, 0,
};
