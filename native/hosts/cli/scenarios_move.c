/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* The move playground in ages_host_cli: flat ground, 30/44/50 degree ramps,
 * 20/35/45 cm stairs, a ledge, a corner, an elevator and two characters walking
 * into each other. The scenario answers the queries round by round, folds every
 * sync state and event into the trace, and reports rounds per tick. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ages/ages_move.h"
#include "move_toyworld.h"
#include "scenarios.h"

#define SET_ID 1u
#define CHARACTERS 12
#define MAX_QUERIES (CHARACTERS * AGES_MOVE_MAX_QUERIES_PER_ROUND)
#define MAX_EVENTS (CHARACTERS * AGES_MOVE_MAX_EVENTS_PER_TICK)
#define ELEVATOR 100u

typedef struct move_demo {
    toy_world toy;
    uint32_t elevator_box;
    ages_move_world world;
    ages_move_character characters[CHARACTERS];
    ages_move_sync_state spawn[CHARACTERS];
    uint64_t rounds, queries, ticks, budget;
    uint32_t max_rounds;
} move_demo;

/* lane (m, right), forward (m), height of the ground under the start (m) */
static const double kLane[CHARACTERS][3] = {
    {-15, 2, 0}, {-12, 2, 0}, {-9, 2, 0}, {-6, 2, 0}, {-3, 2, 0}, {0, 2, 0},
    {3, 2, 0},   {6, 5, 1},   {9, 3, 0},  {12, 6, 0}, {-18, 2, 0}, {-18, 8, 0},
};

typedef struct cooked {
    uint8_t bytes[4096];
    uint64_t size;
} cooked;

static ages_result AGES_CALL cook_write(void* user, const void* data, uint64_t size)
{
    cooked* c = (cooked*)user;
    if (c->size + size > sizeof(c->bytes)) return AGES_ERR_BUFFER_TOO_SMALL;
    memcpy(c->bytes + c->size, data, size);
    c->size += size;
    return AGES_OK;
}

static ages_result register_set(const ages_loader_binding* target)
{
    const ages_move_api* api = (const ages_move_api*)target->desc->api;
    ages_move_mode_desc modes[3];
    ages_move_set_desc desc;
    memset(modes, 0, sizeof modes);
    memset(&desc, 0, sizeof desc);
    modes[0].name_id = ages_name_id("walking");
    modes[0].kind = AGES_MOVE_MODE_WALKING;
    modes[1].name_id = ages_name_id("falling");
    modes[1].kind = AGES_MOVE_MODE_FALLING;
    modes[2].name_id = ages_name_id("flying");
    modes[2].kind = AGES_MOVE_MODE_FLYING;
    desc.size = sizeof desc;
    desc.version = AGES_MOVE_SET_DESC_VERSION;
    desc.modes = modes;
    desc.mode_count = 3;
    desc.default_mode = ages_name_id("falling");

    cooked c;
    c.size = 0;
    const ages_writer w = {&c, cook_write};
    ages_result r = api->set_cook(target->ctx, &desc, &w);
    if (r < 0) return r;
    ages_cview blob;
    memset(&blob, 0, sizeof blob);
    blob.data = c.bytes;
    blob.count = c.size;
    blob.stride = 1;
    return api->asset_register(target->ctx, SET_ID, blob);
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    (void)env;
    (void)state;
    return register_set(target);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    move_demo* d = (move_demo*)state;
    const ages_move_api* api = (const ages_move_api*)env->system.desc->api;
    d->elevator_box = toy_playground(&d->toy, env->space, ELEVATOR);
    const double unit = env->space->meters_per_unit;

    ages_move_world_desc world;
    memset(&world, 0, sizeof world);
    world.size = sizeof world;
    world.version = AGES_MOVE_WORLD_DESC_VERSION;
    world.tick_seconds = 1.0 / 60.0;
    world.flags = AGES_MOVE_WORLD_CHARACTER_COLLISION;
    world.history_capacity = 32;
    world.speculation = AGES_MOVE_SPECULATE_PREVIOUS_TICK;
    ages_result r = api->world_create(env->system.ctx, &world, &d->world);
    for (int i = 0; r >= 0 && i < CHARACTERS; ++i) {
        ages_move_character_desc c;
        memset(&c, 0, sizeof c);
        c.size = sizeof c;
        c.version = AGES_MOVE_CHARACTER_DESC_VERSION;
        c.set_id = SET_ID;
        c.user = (uint64_t)i + 1;
        c.capsule.radius = (float)(0.34 / unit);
        c.capsule.half_height = (float)(0.88 / unit);
        c.role = AGES_MOVE_ROLE_STANDALONE;
        c.flags = AGES_MOVE_CHAR_HANDLE_JUMP | AGES_MOVE_CHAR_HANDLE_STANCE;
        c.position = toy_to(toy_point(&d->toy, kLane[i][0], kLane[i][2] + 0.9, kLane[i][1]));
        r = api->character_create(env->system.ctx, d->world, &c, &d->characters[i]);
        if (r >= 0) {
            memset(&d->spawn[i], 0, sizeof d->spawn[i]);
            d->spawn[i].position = c.position;
            d->spawn[i].mode = ages_name_id("falling");
            d->spawn[i].orientation.w = 1.0f;
        }
    }
    return r;
}

static void write_inputs(ages_cli_env* env, move_demo* d, const ages_move_api* api)
{
    ages_move_input_write writes[CHARACTERS];
    memset(writes, 0, sizeof writes);
    const uint32_t phase = env->frame % 240;
    for (int i = 0; i < CHARACTERS; ++i) {
        ages_move_input_write* w = &writes[i];
        w->character = d->characters[i];
        w->tick = AGES_MOVE_NO_TICK;
        w->input.move_input_type = AGES_MOVE_INPUT_DIRECTIONAL;
        float forward = 1.0f;
        if (i == 0) forward = phase < 120 ? 1.0f : -1.0f;
        if (i == 11) forward = -1.0f; /* walks into character 10 */
        if (i == 9) forward = 0.0f;   /* rides the elevator */
        w->input.move_input.x = env->space->forward.x * forward;
        w->input.move_input.y = env->space->forward.y * forward;
        w->input.move_input.z = env->space->forward.z * forward;
        if ((i == 0 && phase == 60) || (i == 9 && phase == 200) || (i == 5 && phase == 30))
            w->input.flags = AGES_MOVE_INPUT_JUMP_PRESSED | AGES_MOVE_INPUT_JUMP_JUST_PRESSED;
    }
    api->inputs_write(env->system.ctx, writes, CHARACTERS);
}

static ages_result tick(ages_cli_env* env, move_demo* d, const ages_move_api* api)
{
    static ages_move_query queries[MAX_QUERIES];
    static ages_move_query_result results[MAX_QUERIES];
    static ages_move_event events[MAX_EVENTS];
    ages_plugin_ctx* ctx = env->system.ctx;
    uint32_t count = 0;
    ages_result r = api->tick_begin(ctx, d->world, env->frame, 0, &count);
    if (r < 0) return r;

    uint32_t rounds = 0;
    for (uint32_t round = 0; round < AGES_MOVE_MAX_QUERY_ROUNDS; ++round) {
        /* Three ranges, concatenated, as a job system would. */
        uint32_t total = 0;
        for (uint32_t part = 0; part < 3; ++part) {
            const uint32_t begin = count * part / 3, end = count * (part + 1) / 3;
            ages_view view;
            memset(&view, 0, sizeof view);
            view.data = queries + total;
            view.count = MAX_QUERIES - total;
            view.stride = sizeof(queries[0]);
            ages_move_step_packet packet;
            memset(&packet, 0, sizeof packet);
            packet.world = d->world;
            packet.round = round;
            packet.queries = &view;
            uint32_t n = 0;
            r = api->step_range(ctx, &packet, begin, end, &n);
            if (r < 0) return r;
            total += n;
        }
        if (!total) break;
        ++rounds;
        d->queries += total;
        for (uint32_t i = 0; i < total; ++i) toy_query(&d->toy, &queries[i], &results[i]);

        ages_cview qs, rs;
        memset(&qs, 0, sizeof qs);
        memset(&rs, 0, sizeof rs);
        qs.data = queries;
        qs.count = total;
        qs.stride = sizeof(queries[0]);
        rs.data = results;
        rs.count = total;
        rs.stride = sizeof(results[0]);
        ages_move_resolve_packet packet;
        packet.world = d->world;
        packet.queries = &qs;
        packet.results = &rs;
        r = api->resolve_range(ctx, &packet, 0, total / 2);
        if (r >= 0) r = api->resolve_range(ctx, &packet, total / 2, total);
        if (r < 0) return r;
    }
    d->rounds += rounds;
    ++d->ticks;
    if (rounds > d->max_rounds) d->max_rounds = rounds;

    ages_view view;
    memset(&view, 0, sizeof view);
    view.data = events;
    view.count = MAX_EVENTS;
    view.stride = sizeof(events[0]);
    uint32_t n = 0;
    r = api->tick_end(ctx, d->world, &view, &n);
    if (r < 0) return r;
    for (uint32_t i = 0; i < n; ++i) {
        if (events[i].kind == AGES_MOVE_EVENT_QUERY_BUDGET) ++d->budget;
        ages_cli_trace(env, &events[i], sizeof(events[i]));
    }
    return AGES_OK;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    move_demo* d = (move_demo*)state;
    const ages_move_api* api = (const ages_move_api*)env->system.desc->api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const double unit = env->space->meters_per_unit;
    ages_result r = AGES_OK;

    /* The elevator: up and down two metres every four seconds. */
    const uint32_t phase = env->frame % 240;
    const double height = 2.0 * (phase < 120 ? phase : 240 - phase) / 120.0;
    toy_box* box = &d->toy.boxes[d->elevator_box];
    box->center = toy_point(&d->toy, 12, height - 0.2, 6);
    ages_move_body_pose pose;
    memset(&pose, 0, sizeof pose);
    pose.body = ELEVATOR;
    pose.rotation.w = 1.0f;
    pose.position = toy_to(box->center);
    const float speed = (float)((phase < 120 ? 1.0 : -1.0) / unit);
    pose.linear_velocity.x = env->space->up.x * speed;
    pose.linear_velocity.y = env->space->up.y * speed;
    pose.linear_velocity.z = env->space->up.z * speed;
    r = api->bodies_write(ctx, d->world, AGES_MOVE_NO_TICK, &pose, 1);
    if (r < 0) return r;

    if (env->frame && env->frame % 200 == 0)
        for (int i = 1; r >= 0 && i < CHARACTERS; ++i) r = api->character_set_state(ctx, d->characters[i], &d->spawn[i]);
    if (r >= 0 && env->frame % 300 == 100) {
        ages_move_command cmd;
        memset(&cmd, 0, sizeof cmd);
        cmd.character = d->characters[0];
        cmd.tick = AGES_MOVE_NO_TICK;
        cmd.type = AGES_MOVE_CMD_SET_MODE;
        cmd.mode = ages_name_id("flying");
        r = api->commands_queue(ctx, &cmd, 1, 0);
        cmd.tick = env->frame + 40;
        cmd.mode = ages_name_id("falling");
        if (r >= 0) r = api->commands_queue(ctx, &cmd, 1, 0);
    }
    if (r < 0) return r;
    write_inputs(env, d, api);
    r = tick(env, d, api);
    if (r < 0) return r;

    ages_move_sync_state states[CHARACTERS];
    ages_view view;
    memset(&view, 0, sizeof view);
    view.data = states;
    view.count = CHARACTERS;
    view.stride = sizeof(states[0]);
    r = api->sync_states(ctx, d->world, &view);
    if (r < 0) return r;
    ages_cli_trace(env, states, sizeof states);

    ages_transform transforms[CHARACTERS];
    view.data = transforms;
    view.stride = sizeof(transforms[0]);
    ages_move_present_packet present;
    memset(&present, 0, sizeof present);
    present.world = d->world;
    present.alpha = 0.5f;
    present.frame_seconds = 1.0f / 60.0f;
    present.transforms = &view;
    r = api->present_range(ctx, &present, 0, CHARACTERS);
    if (r >= 0) ages_cli_trace(env, transforms, sizeof transforms);
    return r;
}

static void teardown(ages_cli_env* env, void* state)
{
    const move_demo* d = (const move_demo*)state;
    (void)env;
    if (d->ticks)
        printf("move: %llu ticks, host batches per tick mean %.2f max %u, queries per tick %.1f, budget events %llu\n",
               (unsigned long long)d->ticks, (double)d->rounds / (double)d->ticks, d->max_rounds,
               (double)d->queries / (double)d->ticks, (unsigned long long)d->budget);
}

const ages_cli_scenario ages_cli_scenario_move = {
    "move", 0, sizeof(move_demo), assets, setup, frame, teardown,
};
