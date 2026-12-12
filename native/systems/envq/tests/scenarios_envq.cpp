// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The "envq" scenario of the envq host runner (harness.cmake): four small worlds
// against the toy world, driven through the public API only.
//   cover  one agent hiding from a circling threat (donut, trace, distance, dot)
//   flee   one agent leaving a threat (pathing grid, path length, distance)
//   crowd  200 agents asking for cover every 30 frames, 32 slots and 4 rounds a frame
//   guards 64 listeners (sight, hearing, team), 128 moving targets
// A part the library does not build yet prints "envq SKIPPED <name>", which the
// ctest treats as a failure. AGES_ENVQ_BENCH=1 prints timings.
// Everything observed goes into the run hash, so two runs, and a run with state
// swaps, must agree.
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

extern "C" {
#include "scenarios.h"
}
#include "envq_harness.h"

namespace {

constexpr uint32_t kCap = 32;       // requests per slot per round
constexpr uint32_t kSlots = 32;     // most slots any world uses
constexpr uint32_t kCrowd = 200;
constexpr uint32_t kGuards = 64;
constexpr uint32_t kTargets = 128;
constexpr uint32_t kMaxLos = 64;
constexpr uint64_t kTplCover = 1, kTplFlee = 2;
constexpr uint64_t kAgent = 1, kThreat = 2;
constexpr uint64_t kCrowdBase = 1000, kGuardBase = 2000, kTargetBase = 3000;

enum Part { kCover, kFlee, kCrowdPart, kGuardPart, kParts };
const char* const kPartName[kParts] = {"cover", "flee", "crowd", "guards"};

struct QueryStats {
    uint64_t started, finished, failed, items, frames, requests;
};

struct State {
    envq_toy_world toy;
    envq_toy_world toy_guards;
    ages_envq_world world[kParts];
    uint32_t on[kParts];
    ages_envq_query cover, flee;
    ages_envq_query crowd[kCrowd];
    ages_envq_listener guards[kGuards];
    ages_envq_host_request requests[kSlots * kCap];
    ages_envq_host_result results[kSlots * kCap];
    uint32_t counts[kSlots];
    ages_envq_los_request los[kMaxLos];
    ages_envq_los_result los_results[kMaxLos];
    envq_h_loop loop[kParts];
    QueryStats stats[kParts];
    uint64_t percepts, forgotten, los_total, updates;
    uint64_t query_ns, perception_ns;
    uint32_t skipped_flee_template;
};

#define ENVQ_CHECK(expr)                                                                    \
    do {                                                                                    \
        const ages_result r_ = (expr);                                                      \
        if (r_ < 0) {                                                                       \
            fprintf(stderr, "envq scenario: %s:%d: %d from %s\n", __FILE__, __LINE__, (int)r_, #expr); \
            return r_;                                                                      \
        }                                                                                   \
    } while (0)

const ages_envq_api* api_of(const ages_cli_env* env) { return static_cast<const ages_envq_api*>(env->system.api); }

uint64_t now_ns()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}

// Exact ping-pong in [-half, half]: no libm, so every platform moves the same way.
double wave(uint64_t step, double half, double per_step)
{
    const uint64_t period = (uint64_t)(4.0 * half / per_step);
    const double x = (double)(step % period) * per_step;
    return x < 2.0 * half ? x - half : 3.0 * half - x;
}

ages_envq_entity_desc entity(const ages_space* s, uint64_t id, double f, double r, uint32_t team)
{
    ages_envq_entity_desc e;
    memset(&e, 0, sizeof e);
    e.id = id;
    e.pos = envq_toy_pos(s, f, r, 0.0);
    e.team = team;
    e.rot = envq_toy_yaw(s, 0.0);
    e.sight_offset = envq_toy_dir(s, 0.0, 0.0, envq_toy_len(s, 1.2));
    return e;
}

ages_result move_entity(const ages_cli_env* env, ages_envq_world world, uint64_t id, double f, double r, double yaw)
{
    ages_envq_entity_motion m;
    memset(&m, 0, sizeof m);
    m.id = id;
    m.pos = envq_toy_pos(env->space, f, r, 0.0);
    m.rot = envq_toy_yaw(env->space, yaw);
    return api_of(env)->entities_set_motion(env->system.ctx, world, &m, 1);
}

ages_result create_world(const ages_cli_env* env, uint32_t max_queries, uint64_t seed, ages_envq_world* out)
{
    ages_envq_world_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_ENVQ_WORLD_DESC_VERSION;
    d.cell_size = envq_toy_len(env->space, 4.0);
    d.max_queries_per_frame = max_queries;
    d.seed = seed;
    d.max_los_per_update = kMaxLos;
    d.sight_channel = ENVQ_TOY_SIGHT_CHANNEL;
    return api_of(env)->world_create(env->system.ctx, &d, out);
}

ages_result run_query(const ages_cli_env* env, State* s, Part part, uint64_t tpl, uint64_t querier, int mode,
                      ages_vec3 threat, uint64_t user, ages_envq_query* out)
{
    ages_envq_context_value ctxv;
    memset(&ctxv, 0, sizeof ctxv);
    ctxv.context = ENVQ_H_CTX_THREAT;
    ctxv.pos = threat;
    ctxv.rot.w = 1.0f;
    ages_envq_run_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_ENVQ_RUN_DESC_VERSION;
    d.template_id = tpl;
    d.mode = mode;
    d.querier = querier;
    d.querier_team = AGES_ENVQ_NO_TEAM;
    d.querier_rot.w = 1.0f;
    d.user = user;
    d.context_count = 1;
    d.contexts = &ctxv;
    const ages_result r = api_of(env)->query_run(env->system.ctx, s->world[part], &d, out);
    if (r >= 0) ++s->stats[part].started;
    return r;
}

// Steps one world for a frame, then reads, hashes and releases finished queries.
ages_result frame_queries(ages_cli_env* env, State* s, Part part, uint32_t rounds)
{
    const ages_envq_api* api = api_of(env);
    envq_h_loop* l = &s->loop[part];
    l->api = api;
    l->ctx = env->system.ctx;
    l->toy = &s->toy;
    l->world = s->world[part];
    l->capacity = kCap;
    l->rounds = rounds;
    l->max_slots = kSlots;
    l->requests = s->requests;
    l->results = s->results;
    l->counts = s->counts;
    uint32_t finished = 0;
    const uint64_t t0 = now_ns();
    ENVQ_CHECK(envq_h_query_frame(l, &finished, nullptr, nullptr));
    s->query_ns += now_ns() - t0;

    ages_envq_query_event events[64];
    uint32_t n = 0;
    do {
        ENVQ_CHECK(api->query_events_drain(l->ctx, l->world, events, 64, &n));
        for (uint32_t i = 0; i < n; ++i) {
            const ages_envq_query_event& e = events[i];
            ages_envq_query_info info;
            memset(&info, 0, sizeof info);
            info.size = sizeof info;
            info.version = AGES_ENVQ_QUERY_INFO_VERSION;
            ENVQ_CHECK(api->query_info(l->ctx, l->world, e.query, &info));
            QueryStats& st = s->stats[part];
            ++st.finished;
            st.frames += info.frames;
            st.requests += info.host_requests;
            if (e.status != AGES_ENVQ_STATUS_SUCCESS) ++st.failed;
            ages_cli_trace(env, &e.user, sizeof e.user);
            ages_cli_trace(env, &e.status, sizeof e.status);
            if (e.status == AGES_ENVQ_STATUS_SUCCESS) {
                static ages_envq_result_item items[256];
                uint32_t count = 0;
                ENVQ_CHECK(api->query_results(l->ctx, l->world, e.query, items, 256, &count));
                st.items += count;
                for (uint32_t k = 0; k < count; ++k) {
                    ages_cli_trace(env, &items[k].pos, sizeof items[k].pos);
                    ages_cli_trace(env, &items[k].score, sizeof items[k].score);
                    ages_cli_trace(env, &items[k].entity, sizeof items[k].entity);
                }
            }
            ENVQ_CHECK(api->query_release(l->ctx, l->world, e.query));
            if (part == kCover) s->cover.id = AGES_NULL_ID;
            if (part == kFlee) s->flee.id = AGES_NULL_ID;
            if (part == kCrowdPart && e.user < kCrowd) s->crowd[e.user].id = AGES_NULL_ID;
        }
    } while (n == 64);
    return AGES_OK;
}

ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    State* s = static_cast<State*>(state);
    const ages_envq_api* api = static_cast<const ages_envq_api*>(target->api);
    envq_h_template t;
    ENVQ_CHECK(api->template_register(target->ctx, kTplCover, envq_h_cover(env->space, &t)));
    const ages_result r = api->template_register(target->ctx, kTplFlee, envq_h_flee(env->space, &t));
    if (r == AGES_ERR_UNSUPPORTED) {
        s->skipped_flee_template = 1;
        return AGES_OK;
    }
    return r;
}

ages_result setup(ages_cli_env* env, void* state)
{
    State* s = static_cast<State*>(state);
    const ages_envq_api* api = api_of(env);
    ages_plugin_ctx* ctx = env->system.ctx;
    const ages_space* sp = env->space;
    envq_toy_build_arena(&s->toy, sp);
    envq_toy_build_arena(&s->toy_guards, sp);

    for (uint32_t p = 0; p < kParts; ++p) {
        ENVQ_CHECK(create_world(env, p == kCrowdPart ? kSlots : 4, 100 + p, &s->world[p]));
        s->on[p] = 1;
    }
    s->on[kFlee] = !s->skipped_flee_template;

    for (uint32_t p = kCover; p <= kFlee; ++p) {
        ages_envq_entity_desc e[2] = {entity(sp, kAgent, 0.0, 0.0, 1), entity(sp, kThreat, 10.0, 0.0, 2)};
        ENVQ_CHECK(api->entities_upsert(ctx, s->world[p], e, 2));
    }
    for (uint32_t i = 0; i < kCrowd; ++i) {
        const ages_envq_entity_desc e =
            entity(sp, kCrowdBase + i, -17.0 + 1.75 * (i % 20), -16.0 + 3.5 * (i / 20), 1);
        ENVQ_CHECK(api->entities_upsert(ctx, s->world[kCrowdPart], &e, 1));
    }

    // Guards: listeners on team 1 on a grid, targets alternately friends and enemies.
    const ages_envq_listener_config config = envq_h_listener_config(sp, 4.0f);
    for (uint32_t i = 0; i < kGuards; ++i) {
        const ages_envq_entity_desc e = entity(sp, kGuardBase + i, -14.0 + 4.0 * (i % 8), -14.0 + 4.0 * (i / 8), 1);
        ENVQ_CHECK(api->entities_upsert(ctx, s->world[kGuardPart], &e, 1));
    }
    for (uint32_t i = 0; i < kTargets; ++i) {
        ages_envq_entity_desc e = entity(sp, kTargetBase + i, -17.0 + 2.25 * (i % 16), -17.0 + 4.5 * (i / 16),
                                         (i & 1) ? 2u : 1u);
        e.flags = AGES_ENVQ_ENTITY_SIGHT_TARGET;
        ENVQ_CHECK(api->entities_upsert(ctx, s->world[kGuardPart], &e, 1));
    }
    for (uint32_t i = 0; i < kGuards && s->on[kGuardPart]; ++i) {
        ages_envq_listener_desc d;
        memset(&d, 0, sizeof d);
        d.size = sizeof d;
        d.version = AGES_ENVQ_LISTENER_DESC_VERSION;
        d.body = kGuardBase + i;
        d.team = 1;
        d.config = &config;
        d.user = i;
        const ages_result r = api->listener_create(ctx, s->world[kGuardPart], &d, &s->guards[i]);
        if (r == AGES_ERR_UNSUPPORTED) s->on[kGuardPart] = 0;
        else ENVQ_CHECK(r);
    }
    for (uint32_t p = 0; p < kParts; ++p)
        if (!s->on[p]) printf("envq SKIPPED %s\n", kPartName[p]);
    return AGES_OK;
}

ages_result frame_guards(ages_cli_env* env, State* s)
{
    const ages_envq_api* api = api_of(env);
    ages_plugin_ctx* ctx = env->system.ctx;
    const ages_envq_world w = s->world[kGuardPart];
    const ages_space* sp = env->space;
    const uint32_t f = env->frame;
    for (uint32_t i = 0; i < kTargets; ++i) {
        const double tf = wave(f + 37u * i, 17.0, 0.0625);
        const double tr = -17.0 + 4.5 * (i / 16) + 0.125 * (i % 16);
        ENVQ_CHECK(move_entity(env, w, kTargetBase + i, tf, tr, 0.0));
        envq_toy_set_collider(&s->toy_guards, kTargetBase + i, envq_toy_vec(tf, tr, 0.9), envq_toy_vec(0.3, 0.3, 0.9));
    }
    ages_envq_listener_view views[kGuards];
    for (uint32_t i = 0; i < kGuards; ++i) {
        const uint32_t side = ((f / 45u) + i) & 3u; // turn a quarter every 45 frames
        views[i].listener = s->guards[i];
        views[i].eye = envq_toy_pos(sp, -14.0 + 4.0 * (i % 8), -14.0 + 4.0 * (i / 8), 1.6);
        views[i].dir = envq_toy_dir(sp, side == 0 ? 1.0 : side == 2 ? -1.0 : 0.0, side == 1 ? 1.0 : side == 3 ? -1.0 : 0.0, 0.0);
    }
    ENVQ_CHECK(api->listeners_set_view(ctx, w, views, kGuards));

    if (f % 15 == 0 || f % 90 == 7) {
        ages_envq_sense_event e;
        memset(&e, 0, sizeof e);
        const uint32_t who = (f / 15u) % kTargets;
        e.instigator = kTargetBase + who;
        e.location = envq_toy_pos(sp, wave(f + 37u * who, 17.0, 0.0625), -17.0 + 4.5 * (who / 16), 0.0);
        e.strength = 1.0f;
        e.team = (who & 1) ? 2u : 1u;
        if (f % 15 == 0) {
            e.kind = AGES_ENVQ_SENSE_EVENT_NOISE;
        } else { // a team broadcast about an enemy
            e.kind = AGES_ENVQ_SENSE_EVENT_TEAM;
            e.team = 1;
            e.instigator = kTargetBase + (who | 1u);
            e.location2 = e.location;
            e.range = envq_toy_len(sp, 40.0);
        }
        ENVQ_CHECK(api->sense_events_push(ctx, w, &e, 1));
    }
    if (f % 240 == 239) ENVQ_CHECK(api->listener_forget(ctx, w, s->guards[(f / 240u) % kGuards], 0));

    uint32_t n = 0;
    uint64_t t0 = now_ns();
    ENVQ_CHECK(api->perception_update_begin(ctx, w, 1.0f / 60.0f, s->los, kMaxLos, &n));
    s->perception_ns += now_ns() - t0;
    envq_toy_answer_los(&s->toy_guards, s->los, n, s->los_results);
    s->los_total += n;
    ++s->updates;
    t0 = now_ns();
    ENVQ_CHECK(api->perception_update_end(ctx, w, s->los_results, n));
    s->perception_ns += now_ns() - t0;

    ages_envq_perception_event events[64];
    do {
        ENVQ_CHECK(api->perception_events_drain(ctx, w, events, 64, &n));
        for (uint32_t i = 0; i < n; ++i) {
            const ages_envq_perception_event& e = events[i];
            ++(e.kind == AGES_ENVQ_PERCEPT_FORGOTTEN ? s->forgotten : s->percepts);
            ages_cli_trace(env, &e.kind, sizeof e.kind);
            ages_cli_trace(env, &e.sense, sizeof e.sense);
            ages_cli_trace(env, &e.listener_user, sizeof e.listener_user);
            ages_cli_trace(env, &e.entity, sizeof e.entity);
            ages_cli_trace(env, &e.stimulus_location, sizeof e.stimulus_location);
            ages_cli_trace(env, &e.flags, sizeof e.flags);
        }
    } while (n == 64);
    return AGES_OK;
}

ages_result frame(ages_cli_env* env, void* state)
{
    State* s = static_cast<State*>(state);
    const ages_space* sp = env->space;
    const uint32_t f = env->frame;
    const double tf = wave(f, 12.0, 0.0625), tr = wave(f + 150u, 9.0, 0.03125);
    const ages_vec3 threat = envq_toy_pos(sp, tf, tr, 0.0);

    if (s->on[kCover]) {
        ENVQ_CHECK(move_entity(env, s->world[kCover], kAgent, wave(f, 4.0, 0.03125), 0.0, 0.0));
        if (s->cover.id == AGES_NULL_ID && f % 10 == 0)
            ENVQ_CHECK(run_query(env, s, kCover, kTplCover, kAgent,
                                 (f % 20) ? AGES_ENVQ_RUN_RANDOM_BEST_25PCT : AGES_ENVQ_RUN_ALL_MATCHING, threat, 0,
                                 &s->cover));
        ENVQ_CHECK(frame_queries(env, s, kCover, 256));
    }
    if (s->on[kFlee]) {
        if (s->flee.id == AGES_NULL_ID && f % 20 == 0)
            ENVQ_CHECK(run_query(env, s, kFlee, kTplFlee, kAgent, AGES_ENVQ_RUN_SINGLE_BEST, threat, 0, &s->flee));
        ENVQ_CHECK(frame_queries(env, s, kFlee, 256));
    }
    if (s->on[kCrowdPart]) {
        for (uint32_t i = f % 30; i < kCrowd; i += 30)
            if (s->crowd[i].id == AGES_NULL_ID)
                ENVQ_CHECK(run_query(env, s, kCrowdPart, kTplCover, kCrowdBase + i, AGES_ENVQ_RUN_SINGLE_BEST, threat,
                                     i, &s->crowd[i]));
        ENVQ_CHECK(frame_queries(env, s, kCrowdPart, 4));
    }
    if (s->on[kGuardPart]) ENVQ_CHECK(frame_guards(env, s));
    return AGES_OK;
}

void teardown(ages_cli_env* env, void* state)
{
    (void)env;
    const State* s = static_cast<const State*>(state);
    for (uint32_t p = 0; p < kGuardPart; ++p) {
        if (!s->on[p]) continue;
        const QueryStats& q = s->stats[p];
        const double n = q.finished ? (double)q.finished : 1.0;
        printf("envq %s: %llu queries started, %llu finished (%llu without a result), %.2f frames, %.1f requests, "
               "%.1f items per query\n",
               kPartName[p], (unsigned long long)q.started, (unsigned long long)q.finished,
               (unsigned long long)q.failed, q.frames / n, q.requests / n, q.items / n);
    }
    if (s->on[kGuardPart])
        printf("envq guards: %llu updates, %llu sight checks, %llu stimulus events, %llu forgotten\n",
               (unsigned long long)s->updates, (unsigned long long)s->los_total, (unsigned long long)s->percepts,
               (unsigned long long)s->forgotten);
    if (!getenv("AGES_ENVQ_BENCH")) return;
    for (uint32_t p = 0; p < kGuardPart; ++p) {
        const envq_h_loop& l = s->loop[p];
        if (!s->on[p] || !l.frames) continue;
        printf("envq bench %s: %.2f rounds and %.1f requests per frame\n", kPartName[p],
               (double)l.step_rounds / (double)l.frames, (double)l.request_total / (double)l.frames);
    }
    uint64_t steps = 0;
    for (uint32_t p = 0; p < kGuardPart; ++p) steps += s->loop[p].step_rounds;
    printf("envq bench: %.2f us per query round, toy world answers included\n",
           steps ? (double)s->query_ns / 1000.0 / (double)steps : 0.0);
    if (s->updates)
        printf("envq bench guards: %.2f us per perception update\n", (double)s->perception_ns / 1000.0 / (double)s->updates);
}

}  // namespace

extern "C" const ages_cli_scenario ages_cli_scenario_envq;
const ages_cli_scenario ages_cli_scenario_envq = {
    "envq", nullptr, sizeof(State), assets, setup, frame, teardown,
};
