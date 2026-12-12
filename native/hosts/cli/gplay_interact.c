/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* The interaction part of the gplay scenario. This host stands in for the smart
 * object and state machine libraries: it answers each command a frame later, so
 * sessions are in every phase when a swap happens. */
#include <string.h>

#include "scenarios_gplay.h"
#include "systems/gplay/cli/gplay_assets.h"

#define ASSET_MACHINE 20u
#define ASSET_BEHAVIOR 21u
#define SESSIONS 6u

typedef struct interact_state {
    ages_gplay_session sessions[SESSIONS];
    uint32_t machine[SESSIONS];
    uint32_t age[SESSIONS]; /* frames since the session began */
} interact_state;

static const ages_gplay_api* api_of(const ages_loader_binding* b) { return (const ages_gplay_api*)b->api; }

static ages_result begin(ages_cli_env* env, ages_gplay_world world, interact_state* s, uint32_t i)
{
    ages_gplay_session_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_GPLAY_SESSION_DESC_VERSION;
    s->machine[i] = (env->frame / 3u + i) % 2u;
    d.interaction_id = s->machine[i] ? ASSET_MACHINE : ASSET_BEHAVIOR;
    d.agent = 100u + i % 3u;
    d.object = 200u + i;
    d.claim = 300u + env->frame;
    d.flags = (env->frame % 2u) ? AGES_GPLAY_SESSION_MOVE_TO : 0u;
    s->age[i] = 0;
    return api_of(&env->system)->session_begin(env->system.ctx, world, &d, 0, 0, &s->sessions[i]);
}

static ages_result step_session(ages_cli_env* env, ages_gplay_world world, interact_state* s, uint32_t i)
{
    const ages_gplay_api* api = api_of(&env->system);
    ages_plugin_ctx* ctx = env->system.ctx;
    ages_gplay_session_info info;
    memset(&info, 0, sizeof info);
    info.size = sizeof info;
    info.version = AGES_GPLAY_SESSION_INFO_VERSION;
    ages_result r = api->session_info(ctx, world, s->sessions[i], &info);
    if (r < 0) return r;
    ages_cli_trace(env, &info.phase, sizeof info.phase);
    ages_cli_trace(env, &info.result, sizeof info.result);
    ++s->age[i];

    ages_gplay_session_event e = {s->sessions[i], 0, 0};
    if (info.phase == AGES_GPLAY_PHASE_ENDED) {
        r = api->session_release(ctx, world, s->sessions[i]);
        return r < 0 ? r : begin(env, world, s, i);
    } else if (info.phase == AGES_GPLAY_PHASE_MOVING) {
        e.kind = AGES_GPLAY_SESSION_EVENT_MOVE_SUCCEEDED;
    } else if (info.phase == AGES_GPLAY_PHASE_STARTING) {
        e.kind = AGES_GPLAY_SESSION_EVENT_BEHAVIOR_STARTED;
    } else if (s->machine[i]) {
        ages_gplay_task_event t;
        memset(&t, 0, sizeof t);
        t.session = s->sessions[i];
        if (!info.active_task_count) {
            t.kind = AGES_GPLAY_TASK_ENTER;
            for (t.task_kind = 1; t.task_kind <= 2u; ++t.task_kind) {
                r = api->tasks_post(ctx, world, &t, 1);
                if (r < 0) return r;
            }
            return AGES_OK;
        }
        const ages_gplay_slot_event sent = {200u + i, 0, AGES_GPLAY_SLOT_EVENT_SENT, 43u, 0, env->frame};
        r = api->slots_post(ctx, world, &sent, 1);
        if (r < 0 || s->age[i] < 5u + i) return r;
        e.kind = AGES_GPLAY_SESSION_EVENT_HSM_SUCCEEDED;
    } else {
        if (s->age[i] < 4u + i) return AGES_OK;
        e.kind = (env->frame % 11u == 0u) ? AGES_GPLAY_SESSION_EVENT_ABORT
                                          : AGES_GPLAY_SESSION_EVENT_BEHAVIOR_ENDED;
    }
    return api->sessions_post(ctx, world, &e, 1);
}

ages_result gplay_scenario_interact(ages_cli_env* env, const ages_loader_binding* system, ages_gplay_world world,
                                    uint32_t phase, void* part_state)
{
    interact_state* s = (interact_state*)part_state;
    const ages_gplay_api* api = api_of(system);
    ages_result r = AGES_OK;
    if (phase == GPLAY_PART_ASSETS) {
        uint32_t blob[64];
        ages_cview view = {blob, 0, 1, 0};
        view.count = gplay_cli_interaction_machine(blob, sizeof blob);
        r = api->asset_register(system->ctx, ASSET_MACHINE, view);
        if (r < 0) return r;
        view.count = gplay_cli_interaction_behavior(blob, sizeof blob);
        return api->asset_register(system->ctx, ASSET_BEHAVIOR, view);
    }
    if (phase == GPLAY_PART_SETUP) {
        for (uint32_t i = 0; r >= 0 && i < SESSIONS; ++i) r = begin(env, world, s, i);
        return r;
    }

    for (uint32_t i = 0; i < SESSIONS; ++i) {
        r = step_session(env, world, s, i);
        if (r < 0) return r;
    }
    ages_gplay_cmd commands[32];
    uint32_t n = 32u;
    while (n == 32u) {
        r = api->commands_drain(system->ctx, world, commands, 32u, &n);
        if (r < 0) return r;
        for (uint32_t i = 0; i < n; ++i) {
            ages_cli_trace(env, &commands[i].session.id, sizeof commands[i].session.id);
            ages_cli_trace(env, &commands[i].kind, sizeof commands[i].kind);
            ages_cli_trace(env, &commands[i].value, sizeof commands[i].value);
            ages_cli_trace(env, &commands[i].tag, sizeof commands[i].tag);
        }
    }
    return AGES_OK;
}
