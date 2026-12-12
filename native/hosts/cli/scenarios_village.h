/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* The village: the host side shared by the "sobj" and "hsm" scenarios, which
 * differ only in which of the two systems gets hot-swapped.
 *
 * Villagers run a state machine: idle, find a bench, claim a seat, walk to it,
 * use it, release it. The host does what an engine would: it answers the
 * machine's tasks (searching, claiming, walking, using) and disturbs the world
 * (alarms, benches destroyed, disabled or moved, villagers replaced). */
#ifndef AGES_CLI_SCENARIOS_VILLAGE_H
#define AGES_CLI_SCENARIOS_VILLAGE_H

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ages/ages_hsm.h"
#include "ages/ages_sobj.h"
#include "ages/ages_tags.h"
#include "scenarios.h"

#define VILLAGERS 64u
#define BENCHES 20u
#define SEATS 2u
#define FIND_RESULTS 4u
#define BENCH_TEMPLATE 1ull
#define VILLAGER_ASSET 1ull
#define VILLAGE_DT (1.0f / 30.0f)

/* Task kinds of the villager asset. */
enum { TASK_WAIT = 1, TASK_FIND, TASK_WALK, TASK_USE };
/* States, parents first and siblings together. */
enum { ST_VILLAGER, ST_IDLE, ST_WORK, ST_FIND, ST_WALK, ST_USE, ST_COUNT };
enum { PARAM_SPEED, PARAM_USE_FRAMES, PARAM_COUNT };

/* A task the host is running: what a result has to quote. */
typedef struct village_task {
    uint32_t index_plus_1; /* 0 while not active */
    uint32_t activation;
} village_task;

typedef struct villager {
    ages_hsm_instance inst;
    ages_vec3 pos;
    ages_sobj_claim claim; /* null when no seat is held */
    ages_sobj_object bench;
    uint32_t seat;
    village_task find, walk, use;
    uint32_t use_left;
} villager;

typedef struct village {
    ages_sobj_world world;
    ages_sobj_object benches[BENCHES];
    uint32_t disabled; /* bench index + 1 */
    villager people[VILLAGERS];
    uint32_t lcg;
    uint32_t uses, conflicts, empty_searches, invalidated;
    ages_hsm_cmd cmds[VILLAGERS * AGES_HSM_MAX_CMDS_PER_TICK];
} village;

static void village_done(ages_hsm_task_result* done, uint32_t* count, const villager* p, village_task task,
                         int32_t status)
{
    ages_hsm_task_result* r = &done[(*count)++];
    memset(r, 0, sizeof *r);
    r->inst = p->inst;
    r->task_index = task.index_plus_1 - 1;
    r->activation = task.activation;
    r->status = status;
}

static float village_random(village* v, float lo, float hi)
{
    v->lcg = v->lcg * 1664525u + 1013904223u;
    return lo + (hi - lo) * ((float)(v->lcg >> 8) / 16777216.0f);
}

static ages_vec3 village_point(village* v)
{
    ages_vec3 p;
    p.x = village_random(v, -30.0f, 30.0f);
    p.y = village_random(v, -30.0f, 30.0f);
    p.z = 0.0f;
    return p;
}

static ages_transform village_transform(village* v)
{
    ages_transform t;
    memset(&t, 0, sizeof t);
    t.rot.w = 1.0f;
    t.pos = village_point(v);
    t.scale.x = t.scale.y = t.scale.z = 1.0f;
    return t;
}

/* ---- host-owned assets ------------------------------------------------------ */

static ages_result village_register_template(const ages_loader_binding* sobj)
{
    const ages_sobj_api* api = (const ages_sobj_api*)sobj->api;
    ages_sobj_slot_desc slots[SEATS];
    memset(slots, 0, sizeof slots);
    for (uint32_t i = 0; i < SEATS; ++i) {
        slots[i].local.rot.w = 1.0f;
        slots[i].local.pos.x = i ? 0.5f : -0.5f;
        slots[i].local.scale.x = slots[i].local.scale.y = slots[i].local.scale.z = 1.0f;
        slots[i].tags.count = 1;
        slots[i].tags.ids[0] = ages_tag_id("Use.Sit");
    }
    ages_sobj_template_desc desc;
    memset(&desc, 0, sizeof desc);
    desc.size = sizeof desc;
    desc.version = AGES_SOBJ_TEMPLATE_DESC_VERSION;
    desc.slot_count = SEATS;
    desc.slots = slots;
    return api->template_register(sobj->ctx, BENCH_TEMPLATE, &desc);
}

static uint32_t village_float_bits(float f)
{
    uint32_t bits;
    memcpy(&bits, &f, sizeof bits);
    return bits;
}

static ages_result village_register_asset(const ages_loader_binding* hsm)
{
    const ages_hsm_api* api = (const ages_hsm_api*)hsm->api;
    struct {
        ages_hsm_asset_header header;
        ages_hsm_state_def states[ST_COUNT];
        ages_hsm_transition_def transitions[7];
        ages_hsm_task_def tasks[4];
        ages_hsm_param_def params[PARAM_COUNT];
    } blob;
    static const char* const names[ST_COUNT] = {"villager", "idle", "work", "find", "walk", "use"};
    /* parent, first child, children, first transition, transitions, first task, tasks */
    static const uint32_t layout[ST_COUNT][7] = {
        {AGES_HSM_NONE, ST_IDLE, 2, 0, 0, 0, 0},
        {ST_VILLAGER, 0, 0, 0, 1, 0, 1},
        {ST_VILLAGER, ST_FIND, 3, 1, 3, 1, 0},
        {ST_WORK, 0, 0, 4, 1, 1, 1},
        {ST_WORK, 0, 0, 5, 1, 2, 1},
        {ST_WORK, 0, 0, 6, 1, 3, 1},
    };
    memset(&blob, 0, sizeof blob);
    blob.header.magic = AGES_HSM_ASSET_MAGIC;
    blob.header.version = AGES_HSM_ASSET_VERSION;
    blob.header.header_size = sizeof blob.header;
    blob.header.total_size = sizeof blob;
    blob.header.state_count = ST_COUNT;
    blob.header.transition_count = 7;
    blob.header.task_count = 4;
    blob.header.param_count = PARAM_COUNT;
    for (uint32_t i = 0; i < ST_COUNT; ++i) {
        ages_hsm_state_def* s = &blob.states[i];
        s->id = ages_name_id(names[i]);
        s->parent = layout[i][0];
        s->child_begin = layout[i][1];
        s->child_count = layout[i][2];
        s->transition_begin = layout[i][3];
        s->transition_count = layout[i][4];
        s->task_begin = layout[i][5];
        s->task_count = layout[i][6];
    }
    ages_hsm_transition_def* t = blob.transitions;
    t[0].trigger = AGES_HSM_TRIGGER_TIMEOUT; /* idle -> work */
    t[0].seconds = 0.4f;
    t[0].target = ST_WORK;
    t[1].trigger = AGES_HSM_TRIGGER_EVENT; /* work -> idle */
    t[1].event_id = ages_name_id("alarm");
    t[1].target = ST_IDLE;
    t[2].trigger = AGES_HSM_TRIGGER_EVENT;
    t[2].event_id = ages_name_id("seat_lost");
    t[2].target = ST_IDLE;
    t[3].trigger = AGES_HSM_TRIGGER_TASKS_FAILED;
    t[3].target = ST_IDLE;
    t[4].trigger = AGES_HSM_TRIGGER_TASKS_SUCCEEDED; /* find -> walk */
    t[4].target = ST_WALK;
    t[5].trigger = AGES_HSM_TRIGGER_TASKS_SUCCEEDED; /* walk -> use */
    t[5].target = ST_USE;
    t[6].trigger = AGES_HSM_TRIGGER_TASKS_SUCCEEDED; /* use -> idle */
    t[6].target = ST_IDLE;
    blob.tasks[0].kind = TASK_WAIT;
    blob.tasks[1].kind = TASK_FIND;
    blob.tasks[2].kind = TASK_WALK;
    blob.tasks[2].param_offset = PARAM_SPEED;
    blob.tasks[2].param_count = 1;
    blob.tasks[3].kind = TASK_USE;
    blob.tasks[3].param_offset = PARAM_USE_FRAMES;
    blob.tasks[3].param_count = 1;
    blob.params[PARAM_SPEED].type = AGES_HSM_TYPE_F32;
    blob.params[PARAM_SPEED].default_bits = village_float_bits(6.0f);
    blob.params[PARAM_USE_FRAMES].type = AGES_HSM_TYPE_I32;
    blob.params[PARAM_USE_FRAMES].default_bits = 20;

    ages_cview view;
    memset(&view, 0, sizeof view);
    view.data = &blob;
    view.count = sizeof blob;
    view.stride = 1;
    return api->asset_register(hsm->ctx, VILLAGER_ASSET, view);
}

/* ---- setup ------------------------------------------------------------------ */

/* The companion's binding; it is never swapped, so it stays valid. */
static ages_result village_companion(const char* name, ages_loader_binding* out)
{
    ages_loader_plugin* plugin = 0;
    const ages_result r = ages_loader_find(name, &plugin);
    return r < 0 ? r : ages_loader_get(plugin, out);
}

static ages_result village_new_bench(village* v, const ages_loader_binding* sobj, uint32_t index)
{
    const ages_sobj_api* api = (const ages_sobj_api*)sobj->api;
    const ages_transform t = village_transform(v);
    return api->object_create(sobj->ctx, v->world, BENCH_TEMPLATE, &t, 0, index, &v->benches[index]);
}

static ages_result village_new_villager(village* v, const ages_loader_binding* hsm, uint32_t index)
{
    const ages_hsm_api* api = (const ages_hsm_api*)hsm->api;
    villager* p = &v->people[index];
    memset(p, 0, sizeof *p);
    p->pos = village_point(v);
    ages_result r = api->instance_create(hsm->ctx, VILLAGER_ASSET, index, &p->inst);
    if (r < 0) return r;
    ages_hsm_param_write speed;
    speed.inst = p->inst;
    speed.index = PARAM_SPEED;
    speed.bits = village_float_bits(village_random(v, 4.0f, 9.0f));
    return api->params_write(hsm->ctx, &speed, 1);
}

static ages_result village_setup(ages_cli_env* env, village* v, const ages_loader_binding* sobj,
                                 const ages_loader_binding* hsm)
{
    const ages_sobj_api* so = (const ages_sobj_api*)sobj->api;
    (void)env;
    v->lcg = 2024u;
    ages_sobj_world_desc world;
    memset(&world, 0, sizeof world);
    world.size = sizeof world;
    world.version = AGES_SOBJ_WORLD_DESC_VERSION;
    world.cell_size = 8.0f;
    ages_result r = so->world_create(sobj->ctx, &world, &v->world);
    if (r < 0) return r;
    ages_sobj_tag_def tags[2];
    tags[0].id = ages_tag_id("Use");
    tags[0].parent_id = 0;
    tags[1].id = ages_tag_id("Use.Sit");
    tags[1].parent_id = tags[0].id;
    r = so->tags_define(sobj->ctx, v->world, tags, 2);
    for (uint32_t i = 0; r >= 0 && i < BENCHES; ++i)
        r = village_new_bench(v, sobj, i);
    for (uint32_t i = 0; r >= 0 && i < VILLAGERS; ++i)
        r = village_new_villager(v, hsm, i);
    return r;
}

/* ---- one frame -------------------------------------------------------------- */

static villager* village_by_inst(village* v, ages_hsm_instance inst)
{
    for (uint32_t i = 0; i < VILLAGERS; ++i)
        if (v->people[i].inst.id == inst.id) return &v->people[i];
    return 0;
}

static ages_result village_disturb(ages_cli_env* env, village* v, const ages_loader_binding* sobj,
                                   const ages_loader_binding* hsm)
{
    const ages_sobj_api* so = (const ages_sobj_api*)sobj->api;
    const ages_hsm_api* sm = (const ages_hsm_api*)hsm->api;
    const uint32_t f = env->frame;
    ages_result r = AGES_OK;
    if (f % 37 == 36) { /* a bench is destroyed and another appears */
        const uint32_t i = (uint32_t)village_random(v, 0.0f, (float)BENCHES) % BENCHES;
        r = so->object_destroy(sobj->ctx, v->world, v->benches[i]);
        if (r < 0) return r;
        if (v->disabled == i + 1) v->disabled = 0;
        r = village_new_bench(v, sobj, i);
        if (r < 0) return r;
    }
    if (f % 41 == 40) { /* one bench at a time is out of order */
        if (v->disabled) r = so->object_set_enabled(sobj->ctx, v->world, v->benches[v->disabled - 1], 1);
        if (r < 0) return r;
        const uint32_t i = (uint32_t)village_random(v, 0.0f, (float)BENCHES) % BENCHES;
        v->disabled = i + 1;
        r = so->object_set_enabled(sobj->ctx, v->world, v->benches[i], 0);
        if (r < 0) return r;
    }
    if (f % 29 == 28) { /* a bench is carried somewhere else */
        const uint32_t i = (uint32_t)village_random(v, 0.0f, (float)BENCHES) % BENCHES;
        const ages_transform t = village_transform(v);
        r = so->objects_set_transforms(sobj->ctx, v->world, &v->benches[i], &t, 1);
        if (r < 0) return r;
    }
    if (f % 101 == 100) { /* a villager leaves and another arrives: handle reuse */
        const uint32_t i = (uint32_t)village_random(v, 0.0f, (float)VILLAGERS) % VILLAGERS;
        if (v->people[i].claim.id) r = so->release(sobj->ctx, v->world, v->people[i].claim);
        if (r < 0) return r;
        const ages_hsm_instance old = v->people[i].inst;
        r = sm->instance_destroy(hsm->ctx, old);
        if (r < 0) return r;
        if (sm->instance_destroy(hsm->ctx, old) != AGES_ERR_INVALID_HANDLE) return AGES_ERR_INTERNAL;
        r = village_new_villager(v, hsm, i);
        if (r < 0) return r;
    }
    if (f % 53 == 52) { /* an alarm sends some villagers back to idle */
        for (uint32_t i = f % 7; i < VILLAGERS; i += 7) {
            ages_hsm_event_in e;
            memset(&e, 0, sizeof e);
            e.inst = v->people[i].inst;
            e.event_id = ages_name_id("alarm");
            e.payload = f;
            r = sm->events_post(hsm->ctx, &e, 1);
            if (r < 0) return r;
        }
    }
    return AGES_OK;
}

/* Seats lost with their bench: tell the owner's state machine. */
static ages_result village_events(ages_cli_env* env, village* v, const ages_loader_binding* sobj,
                                  const ages_loader_binding* hsm)
{
    const ages_sobj_api* so = (const ages_sobj_api*)sobj->api;
    const ages_hsm_api* sm = (const ages_hsm_api*)hsm->api;
    ages_sobj_event events[32];
    uint32_t n = 0;
    do {
        ages_result r = so->events_drain(sobj->ctx, v->world, events, 32, &n);
        if (r < 0) return r;
        ages_cli_trace(env, events, (uint64_t)n * sizeof events[0]);
        for (uint32_t i = 0; i < n; ++i) {
            if (events[i].kind != AGES_SOBJ_EVENT_INVALIDATED) continue;
            const uint64_t who = events[i].claimer;
            if (!who || who > VILLAGERS) return AGES_ERR_INTERNAL;
            villager* p = &v->people[who - 1];
            if (p->claim.id != events[i].claim.id) continue;
            p->claim.id = AGES_NULL_ID;
            ++v->invalidated;
            ages_hsm_event_in e;
            memset(&e, 0, sizeof e);
            e.inst = p->inst;
            e.event_id = ages_name_id("seat_lost");
            r = sm->events_post(hsm->ctx, &e, 1);
            if (r < 0) return r;
        }
    } while (n == 32);
    return AGES_OK;
}

/* Tick in two ranges, as a job system would, and act on the commands. */
static ages_result village_tick(ages_cli_env* env, village* v, const ages_loader_binding* sobj,
                                const ages_loader_binding* hsm)
{
    const ages_sobj_api* so = (const ages_sobj_api*)sobj->api;
    const ages_hsm_api* sm = (const ages_hsm_api*)hsm->api;
    uint32_t count = 0;
    ages_result r = sm->instance_count(hsm->ctx, &count);
    if (r < 0) return r;
    if (count != VILLAGERS) return AGES_ERR_INTERNAL;
    const uint32_t half = VILLAGERS / 2;
    for (uint32_t part = 0; part < 2; ++part) {
        ages_view view;
        memset(&view, 0, sizeof view);
        view.data = v->cmds;
        view.count = (uint64_t)half * AGES_HSM_MAX_CMDS_PER_TICK;
        view.stride = sizeof v->cmds[0];
        uint32_t n = 0;
        r = sm->tick_range(hsm->ctx, VILLAGE_DT, part * half, (part + 1) * half, &view, &n);
        if (r < 0) return r;
        ages_cli_trace(env, v->cmds, (uint64_t)n * sizeof v->cmds[0]);
        for (uint32_t i = 0; i < n; ++i) {
            const ages_hsm_cmd* c = &v->cmds[i];
            villager* p = village_by_inst(v, c->inst);
            if (!p) return AGES_ERR_INTERNAL;
            if (c->kind == AGES_HSM_CMD_STATE_EXIT && c->state == ST_WORK && p->claim.id) {
                r = so->release(sobj->ctx, v->world, p->claim); /* however work ended */
                if (r < 0) return r;
                p->claim.id = AGES_NULL_ID;
            }
            if (c->kind != AGES_HSM_CMD_TASK_ENTER && c->kind != AGES_HSM_CMD_TASK_EXIT) continue;
            village_task active = {0, 0};
            if (c->kind == AGES_HSM_CMD_TASK_ENTER) {
                active.index_plus_1 = c->task_index + 1;
                active.activation = c->activation;
            }
            if (c->task_kind == TASK_FIND) p->find = active;
            if (c->task_kind == TASK_WALK) p->walk = active;
            if (c->task_kind == TASK_USE) {
                p->use = active;
                if (!active.index_plus_1 || !p->claim.id) continue;
                r = so->use(sobj->ctx, v->world, p->claim);
                if (r < 0) return r;
                r = sm->params_read(hsm->ctx, p->inst, c->param_offset, 1, &p->use_left);
                if (r < 0) return r;
            }
        }
    }
    return AGES_OK;
}

/* Search for every villager that wants a seat in one batch, then claim in one batch. */
static ages_result village_find(ages_cli_env* env, village* v, const ages_loader_binding* sobj,
                                ages_hsm_task_result* done, uint32_t* done_count)
{
    const ages_sobj_api* so = (const ages_sobj_api*)sobj->api;
    ages_sobj_query queries[VILLAGERS];
    ages_sobj_query_result results[VILLAGERS * FIND_RESULTS];
    uint32_t counts[VILLAGERS];
    uint32_t who[VILLAGERS];
    uint32_t n = 0;
    for (uint32_t i = 0; i < VILLAGERS; ++i) {
        const villager* p = &v->people[i];
        if (!p->find.index_plus_1 || p->claim.id) continue;
        ages_sobj_query* q = &queries[n];
        memset(q, 0, sizeof *q);
        q->center = p->pos;
        q->radius = 40.0f;
        q->state_mask = AGES_SOBJ_SLOT_FREE;
        q->max_results = FIND_RESULTS;
        q->require_any.count = 1;
        q->require_any.ids[0] = ages_tag_id("Use");
        who[n++] = i;
    }
    if (!n) return AGES_OK;
    ages_cview qv;
    ages_view rv, cv;
    memset(&qv, 0, sizeof qv);
    memset(&rv, 0, sizeof rv);
    memset(&cv, 0, sizeof cv);
    qv.data = queries;
    qv.count = n;
    qv.stride = sizeof queries[0];
    rv.data = results;
    rv.count = (uint64_t)n * FIND_RESULTS;
    rv.stride = sizeof results[0];
    cv.data = counts;
    cv.count = n;
    cv.stride = sizeof counts[0];
    ages_result r = so->query_range(sobj->ctx, v->world, &qv, 0, n, FIND_RESULTS, &rv, &cv);
    if (r < 0) return r;

    ages_sobj_claim_request requests[VILLAGERS];
    uint32_t asking[VILLAGERS];
    uint32_t m = 0;
    for (uint32_t i = 0; i < n; ++i) {
        villager* p = &v->people[who[i]];
        ages_cli_trace(env, &results[i * FIND_RESULTS], (uint64_t)counts[i] * sizeof results[0]);
        if (!counts[i]) { /* nothing free in reach: the task fails */
            ++v->empty_searches;
            village_done(done, done_count, p, p->find, AGES_HSM_TASK_FAILED);
            continue;
        }
        const ages_sobj_query_result* best = &results[i * FIND_RESULTS];
        memset(&requests[m], 0, sizeof requests[m]);
        requests[m].object = best->object;
        requests[m].slot = best->slot;
        requests[m].claimer = who[i] + 1u;
        asking[m++] = who[i];
    }
    ages_sobj_claim_result claims[VILLAGERS];
    r = so->claim_batch(sobj->ctx, v->world, requests, m, claims);
    if (r < 0) return r;
    for (uint32_t i = 0; i < m; ++i) {
        villager* p = &v->people[asking[i]];
        ages_cli_trace(env, &claims[i].claim.id, sizeof claims[i].claim.id);
        ages_cli_trace(env, &claims[i].result, sizeof claims[i].result);
        if (claims[i].result == AGES_ERR_STATE) { /* someone was quicker: search again next frame */
            ++v->conflicts;
            continue;
        }
        if (claims[i].result != AGES_OK) return claims[i].result;
        p->claim = claims[i].claim;
        p->bench = requests[i].object;
        p->seat = requests[i].slot;
        village_done(done, done_count, p, p->find, AGES_HSM_TASK_SUCCEEDED);
    }
    return AGES_OK;
}

/* Walking and using are the engine's job. */
static ages_result village_act(ages_cli_env* env, village* v, const ages_loader_binding* sobj,
                               const ages_loader_binding* hsm, ages_hsm_task_result* done, uint32_t* done_count)
{
    const ages_sobj_api* so = (const ages_sobj_api*)sobj->api;
    const ages_hsm_api* sm = (const ages_hsm_api*)hsm->api;
    for (uint32_t i = 0; i < VILLAGERS; ++i) {
        villager* p = &v->people[i];
        if (p->walk.index_plus_1 && p->claim.id) {
            ages_sobj_slot_info info;
            memset(&info, 0, sizeof info);
            info.size = sizeof info;
            info.version = AGES_SOBJ_SLOT_INFO_VERSION;
            ages_result r = so->slot_get(sobj->ctx, v->world, p->bench, p->seat, &info);
            if (r < 0) return r;
            if (info.claim.id != p->claim.id) return AGES_ERR_INTERNAL;
            uint32_t bits = 0;
            r = sm->params_read(hsm->ctx, p->inst, PARAM_SPEED, 1, &bits);
            if (r < 0) return r;
            float speed;
            memcpy(&speed, &bits, sizeof speed);
            const float dx = info.world.pos.x - p->pos.x, dy = info.world.pos.y - p->pos.y;
            const float d = sqrtf(dx * dx + dy * dy), step = speed * VILLAGE_DT;
            if (d <= step) {
                p->pos = info.world.pos;
                village_done(done, done_count, p, p->walk, AGES_HSM_TASK_SUCCEEDED);
            } else {
                p->pos.x += dx / d * step;
                p->pos.y += dy / d * step;
            }
        }
        if (p->use.index_plus_1 && p->claim.id && p->use_left && !--p->use_left) {
            ++v->uses;
            village_done(done, done_count, p, p->use, AGES_HSM_TASK_SUCCEEDED);
        }
        ages_cli_trace(env, &p->pos, sizeof p->pos);
    }
    return AGES_OK;
}

static ages_result village_frame(ages_cli_env* env, village* v, const ages_loader_binding* sobj,
                                 const ages_loader_binding* hsm)
{
    const ages_hsm_api* sm = (const ages_hsm_api*)hsm->api;
    ages_result r = village_disturb(env, v, sobj, hsm);
    if (r >= 0) r = village_events(env, v, sobj, hsm);
    if (r >= 0) r = village_tick(env, v, sobj, hsm);
    if (r < 0) return r;
    ages_hsm_task_result done[VILLAGERS * 2];
    uint32_t count = 0;
    r = village_find(env, v, sobj, done, &count);
    if (r >= 0) r = village_act(env, v, sobj, hsm, done, &count);
    if (r >= 0) r = sm->task_results(hsm->ctx, done, count);
    return r;
}

static void village_report(const village* v)
{
    printf("  village: %u seats used, %u claim conflicts, %u empty searches, %u claims invalidated\n", v->uses,
           v->conflicts, v->empty_searches, v->invalidated);
}

#endif
