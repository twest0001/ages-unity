/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* The toy system: 64 counters, ticked every frame, with one destroyed and
 * recreated every 7th frame so handle reuse crosses swaps. Uses only the v1
 * functions, so it runs on both builds. */
#include "ages_counter.h"
#include "scenarios.h"

#define COUNTERS 64

typedef struct counter_state {
    ages_counter_id ids[COUNTERS];
    uint32_t lcg; /* host-side randomness */
} counter_state;

static ages_result setup(ages_cli_env* env, void* state)
{
    counter_state* s = (counter_state*)state;
    const ages_counter_api* api = (const ages_counter_api*)env->system.api;
    s->lcg = 12345u;
    int64_t probe = 0; /* exercises the host's parallel_for from inside the library */
    const ages_result p = env->system.desc->query(env->system.ctx, "probe_parallel", &probe);
    if (p < 0) return p;
    for (int i = 0; i < COUNTERS; ++i) {
        const ages_result r = api->create(env->system.ctx, &s->ids[i]);
        if (r < 0) return r;
    }
    return AGES_OK;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    counter_state* s = (counter_state*)state;
    const ages_counter_api* api = (const ages_counter_api*)env->system.api;
    ages_result r = api->tick(env->system.ctx);
    if (r < 0) return r;
    s->lcg = s->lcg * 1664525u + 1013904223u;
    const uint32_t pick = (s->lcg >> 16) % COUNTERS;
    uint64_t value = 0;
    r = api->get(env->system.ctx, s->ids[pick], &value); /* the id survived any swap */
    if (r < 0) return r;
    ages_cli_trace(env, &value, sizeof value);
    if (env->frame % 7 == 6) {
        const ages_counter_id old = s->ids[pick];
        r = api->destroy(env->system.ctx, old);
        if (r < 0) return r;
        if (api->get(env->system.ctx, old, &value) != AGES_ERR_INVALID_HANDLE) return AGES_ERR_INTERNAL;
        r = api->create(env->system.ctx, &s->ids[pick]);
        if (r < 0) return r;
        ages_cli_trace(env, &s->ids[pick].id, sizeof s->ids[pick].id);
    }
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_counter = {
    "counter", 0, sizeof(counter_state), 0, setup, frame, 0,
};
