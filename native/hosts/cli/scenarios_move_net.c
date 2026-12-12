/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Prediction over a loopback: one server world and two client worlds in one
 * process, 150 ms round trip with 20 ms of jitter, on a flat floor. Frames
 * before LOSSY_FROM lose nothing and must cause no correction. From then on 5%
 * of the packets are lost, and at MISPREDICT the server moves client 0's
 * character aside; the client must correct itself within CONVERGE_TICKS without
 * a visible snap. Run it with --frames 3600 to see both parts.
 *
 * The loopback, its random numbers and the measurements are host state, so they
 * survive a hot-swap; everything the library knows travels in its state. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ages/ages_move.h"
#include "move_toyworld.h"
#include "scenarios.h"

#define SET_ID 1u
#define CLIENTS 2
#define PEERS 2                     /* characters per world: one per client */
#define HISTORY 64
#define LOSSY_FROM 3000u
#define MISPREDICT 3300u
#define MISPREDICT_METERS 0.07      /* past the 5 cm reconcile tolerance */
#define CONVERGE_TICKS 30
#define ONE_WAY_TICKS 4.5           /* 75 ms at 60 Hz */
#define JITTER_TICKS 0.6            /* +- 10 ms */
#define LOSS_PERCENT 5
#define QUEUE 64
#define TICK_SECONDS (1.0 / 60.0)
#define MAX_QUERIES (PEERS * AGES_MOVE_MAX_QUERIES_PER_ROUND)
#define MAX_EVENTS (PEERS * AGES_MOVE_MAX_EVENTS_PER_TICK)

typedef struct packet {
    double due;                     /* frame it arrives at; < 0: free */
    uint32_t size;
    uint32_t about;                 /* which client's character it is about */
    uint8_t data[AGES_MOVE_NET_MAX_INPUT_BYTES];
} packet;

typedef struct link_queue {
    packet packets[QUEUE];
} link_queue;

typedef struct net_demo {
    toy_world toy;
    ages_move_world server;
    ages_move_world client[CLIENTS];
    ages_move_character server_character[CLIENTS];
    ages_move_character view[CLIENTS][PEERS]; /* client c's handle for peer p */
    link_queue up[CLIENTS], down[CLIENTS];
    uint64_t random;
    int64_t tick[CLIENTS + 1];                /* last tick run: clients, then the server */
    /* measurements of client 0's character */
    ages_vec3 shown;                          /* last frame's rendered position */
    int has_shown;
    double max_step;                          /* cm, from LOSSY_FROM on */
    double max_step_lossless;                 /* cm */
    uint32_t corrections_lossless[CLIENTS], corrections_lossy[CLIENTS];
    uint32_t burst_start, burst_last, longest_burst, mispredict_end;
    uint32_t sent, lost, max_owner_bytes, max_input_bytes, resim_ticks, frames;
} net_demo;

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

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    const ages_move_api* api = (const ages_move_api*)target->desc->api;
    ages_move_mode_desc modes[2];
    ages_move_set_desc desc;
    cooked c;
    ages_cview blob;
    const ages_writer writer = {&c, cook_write};
    ages_result r;
    (void)env;
    (void)state;
    memset(modes, 0, sizeof modes);
    memset(&desc, 0, sizeof desc);
    modes[0].name_id = ages_name_id("walking");
    modes[0].kind = AGES_MOVE_MODE_WALKING;
    modes[1].name_id = ages_name_id("falling");
    modes[1].kind = AGES_MOVE_MODE_FALLING;
    desc.size = sizeof desc;
    desc.version = AGES_MOVE_SET_DESC_VERSION;
    desc.modes = modes;
    desc.mode_count = 2;
    desc.default_mode = ages_name_id("walking");
    c.size = 0;
    r = api->set_cook(target->ctx, &desc, &writer);
    if (r < 0) return r;
    memset(&blob, 0, sizeof blob);
    blob.data = c.bytes;
    blob.count = c.size;
    blob.stride = 1;
    return api->asset_register(target->ctx, SET_ID, blob);
}

static ages_result make_world(ages_cli_env* env, ages_move_world* out)
{
    const ages_move_api* api = (const ages_move_api*)env->system.desc->api;
    ages_move_world_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_MOVE_WORLD_DESC_VERSION;
    d.tick_seconds = TICK_SECONDS;
    d.flags = AGES_MOVE_WORLD_NETWORKED;
    d.history_capacity = HISTORY;
    d.speculation = AGES_MOVE_SPECULATE_PREVIOUS_TICK;
    return api->world_create(env->system.ctx, &d, out);
}

static ages_result make_character(ages_cli_env* env, const net_demo* d, ages_move_world world, int peer, int32_t role,
                                  ages_move_character* out)
{
    const ages_move_api* api = (const ages_move_api*)env->system.desc->api;
    const double unit = env->space->meters_per_unit;
    ages_move_character_desc c;
    memset(&c, 0, sizeof c);
    c.size = sizeof c;
    c.version = AGES_MOVE_CHARACTER_DESC_VERSION;
    c.set_id = SET_ID;
    c.user = (uint64_t)peer + 1;
    c.capsule.radius = (float)(0.34 / unit);
    c.capsule.half_height = (float)(0.88 / unit);
    c.role = role;
    c.start_mode = ages_name_id("walking");
    c.flags = AGES_MOVE_CHAR_HANDLE_JUMP | AGES_MOVE_CHAR_HANDLE_STANCE;
    c.position = toy_to(toy_point(&d->toy, peer ? 8.0 : -8.0, 0.9, 0.0));
    return api->character_create(env->system.ctx, world, &c, out);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    net_demo* d = (net_demo*)state;
    ages_result r;
    int c, p;
    toy_init(&d->toy, env->space);
    toy_add_box(&d->toy, 0, -0.5, 0, 60, 0.5, 60, 0);
    d->random = 0x9e3779b97f4a7c15ull;
    for (c = 0; c < CLIENTS; ++c)
        for (p = 0; p < QUEUE; ++p) d->up[c].packets[p].due = d->down[c].packets[p].due = -1.0;

    r = make_world(env, &d->server);
    for (p = 0; r >= 0 && p < PEERS; ++p)
        r = make_character(env, d, d->server, p, AGES_MOVE_ROLE_AUTHORITY, &d->server_character[p]);
    for (c = 0; r >= 0 && c < CLIENTS; ++c) {
        r = make_world(env, &d->client[c]);
        for (p = 0; r >= 0 && p < PEERS; ++p)
            r = make_character(env, d, d->client[c], p,
                               p == c ? AGES_MOVE_ROLE_AUTONOMOUS : AGES_MOVE_ROLE_SIMULATED, &d->view[c][p]);
    }
    return r;
}

/* ---- the loopback ---------------------------------------------------------- */

static uint32_t random_below(net_demo* d, uint32_t n)
{
    d->random = d->random * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)((d->random >> 33) % n);
}

static void send(ages_cli_env* env, net_demo* d, link_queue* q, uint32_t about, const uint8_t* data, uint32_t size)
{
    int i;
    ++d->sent;
    if (env->frame >= LOSSY_FROM && random_below(d, 100) < LOSS_PERCENT) {
        ++d->lost;
        return;
    }
    for (i = 0; i < QUEUE; ++i) {
        packet* p = &q->packets[i];
        if (p->due >= 0) continue;
        p->due = env->frame + ONE_WAY_TICKS + ((int)random_below(d, 2001) - 1000) * (JITTER_TICKS / 1000.0);
        p->size = size;
        p->about = about;
        memcpy(p->data, data, size);
        return;
    }
    ++d->lost; /* the queue is full: it never is at these rates */
}

/* The packets that have arrived, oldest slot first; the caller frees them. */
static uint32_t arrived(link_queue* q, uint32_t frame, packet** out, uint32_t capacity)
{
    uint32_t n = 0;
    int i;
    for (i = 0; i < QUEUE && n < capacity; ++i)
        if (q->packets[i].due >= 0 && q->packets[i].due <= frame) out[n++] = &q->packets[i];
    return n;
}

/* ---- one tick of one world ------------------------------------------------ */

static ages_result run_tick(ages_cli_env* env, net_demo* d, ages_move_world world, int64_t tick, uint32_t flags)
{
    const ages_move_api* api = (const ages_move_api*)env->system.desc->api;
    ages_plugin_ctx* ctx = env->system.ctx;
    static ages_move_query queries[MAX_QUERIES];
    static ages_move_query_result results[MAX_QUERIES];
    static ages_move_event events[MAX_EVENTS];
    ages_view view;
    uint32_t count = 0, round, i, n = 0;
    ages_result r = api->tick_begin(ctx, world, tick, flags, &count);
    if (r < 0) return r;
    for (round = 0; round < AGES_MOVE_MAX_QUERY_ROUNDS; ++round) {
        ages_move_step_packet step;
        ages_move_resolve_packet resolve;
        ages_cview qs, rs;
        uint32_t total = 0;
        memset(&view, 0, sizeof view);
        view.data = queries;
        view.count = MAX_QUERIES;
        view.stride = sizeof(queries[0]);
        memset(&step, 0, sizeof step);
        step.world = world;
        step.round = round;
        step.queries = &view;
        r = api->step_range(ctx, &step, 0, count, &total);
        if (r < 0) return r;
        if (!total) break;
        for (i = 0; i < total; ++i) toy_query(&d->toy, &queries[i], &results[i]);
        memset(&qs, 0, sizeof qs);
        memset(&rs, 0, sizeof rs);
        qs.data = queries;
        qs.count = total;
        qs.stride = sizeof(queries[0]);
        rs.data = results;
        rs.count = total;
        rs.stride = sizeof(results[0]);
        resolve.world = world;
        resolve.queries = &qs;
        resolve.results = &rs;
        r = api->resolve_range(ctx, &resolve, 0, total);
        if (r < 0) return r;
    }
    memset(&view, 0, sizeof view);
    view.data = events;
    view.count = MAX_EVENTS;
    view.stride = sizeof(events[0]);
    r = api->tick_end(ctx, world, &view, &n);
    if (r < 0) return r;
    for (i = 0; i < n; ++i) ages_cli_trace(env, &events[i], sizeof(events[i]));
    return AGES_OK;
}

/* ---- what the players press ------------------------------------------------ */

static ages_result press(ages_cli_env* env, const net_demo* d, int c)
{
    const ages_move_api* api = (const ages_move_api*)env->system.desc->api;
    ages_move_input_write w;
    ages_vec3 dir;
    const uint32_t f = env->frame;
    memset(&w, 0, sizeof w);
    w.character = d->view[c][c];
    w.tick = AGES_MOVE_NO_TICK;
    w.input.move_input_type = AGES_MOVE_INPUT_DIRECTIONAL;
    w.input.control_rotation.w = 1.0f;
    w.input.root_motion_rotation.w = 1.0f;
    if (c == 0) {
        /* Walks back and forth. */
        const float s = (f / 90) % 2 ? -1.0f : 1.0f;
        dir.x = env->space->forward.x * s;
        dir.y = env->space->forward.y * s;
        dir.z = env->space->forward.z * s;
    } else {
        /* Walks a square, jumps and crouches. */
        const uint32_t side = (f / 60) % 4;
        const ages_vec3 a = side % 2 ? env->space->right : env->space->forward;
        const float s = side >= 2 ? -1.0f : 1.0f;
        dir.x = a.x * s;
        dir.y = a.y * s;
        dir.z = a.z * s;
        if (f % 170 == 60) w.input.flags |= AGES_MOVE_INPUT_JUMP_PRESSED | AGES_MOVE_INPUT_JUMP_JUST_PRESSED;
        if (f % 400 >= 300) w.input.flags |= AGES_MOVE_INPUT_WANTS_CROUCH;
    }
    w.input.move_input = dir;
    w.input.orientation_intent = dir;
    return api->inputs_write(env->system.ctx, &w, 1);
}

/* ---- the server ------------------------------------------------------------- */

static ages_result server_frame(ages_cli_env* env, net_demo* d)
{
    const ages_move_api* api = (const ages_move_api*)env->system.desc->api;
    ages_plugin_ctx* ctx = env->system.ctx;
    ages_move_net_packet in[QUEUE * CLIENTS];
    packet* due[QUEUE * CLIENTS];
    ages_move_sync_state states[PEERS];
    ages_view view;
    uint32_t n = 0, i;
    int64_t resim = 0;
    ages_result r;
    int c, p;

    memset(in, 0, sizeof in);
    for (c = 0; c < CLIENTS; ++c) {
        const uint32_t got = arrived(&d->up[c], env->frame, due + n, QUEUE);
        for (i = n; i < n + got; ++i) {
            memset(&in[i], 0, sizeof in[i]);
            in[i].character = d->server_character[due[i]->about];
            in[i].data = due[i]->data;
            in[i].size = due[i]->size;
        }
        n += got;
    }
    r = api->net_receive(ctx, d->server, in, n, &resim);
    if (r < 0) return r;
    for (i = 0; i < n; ++i) due[i]->due = -1.0;

    r = run_tick(env, d, d->server, env->frame, 0);
    if (r < 0) return r;
    d->tick[CLIENTS] = env->frame;

    if (env->frame == MISPREDICT) {
        /* Something the client could not predict: moved aside on the server only. */
        const double aside = MISPREDICT_METERS / env->space->meters_per_unit;
        memset(&view, 0, sizeof view);
        view.data = states;
        view.count = PEERS;
        view.stride = sizeof(states[0]);
        r = api->sync_states(ctx, d->server, &view);
        if (r < 0) return r;
        states[0].position.x += (float)(env->space->right.x * aside);
        states[0].position.y += (float)(env->space->right.y * aside);
        states[0].position.z += (float)(env->space->right.z * aside);
        r = api->character_set_state(ctx, d->server_character[0], &states[0]);
        if (r < 0) return r;
        /* The history of the moved character restarts with the next tick. */
        return AGES_OK;
    }

    for (c = 0; c < CLIENTS; ++c)
        for (p = 0; p < PEERS; ++p) {
            uint8_t bytes[AGES_MOVE_NET_MAX_INPUT_BYTES];
            uint32_t size = 0;
            memset(&view, 0, sizeof view);
            view.data = bytes;
            view.count = sizeof bytes;
            view.stride = 1;
            r = api->net_pack_state(ctx, d->server_character[p], env->frame,
                                    p == c ? AGES_MOVE_NET_OWNER : AGES_MOVE_NET_PROXY, &view, &size);
            if (r < 0) return r;
            if (p == c && size > d->max_owner_bytes) d->max_owner_bytes = size;
            ages_cli_trace(env, bytes, size);
            send(env, d, &d->down[c], (uint32_t)p, bytes, size);
        }
    return AGES_OK;
}

/* ---- a client --------------------------------------------------------------- */

static void note_correction(net_demo* d, uint32_t frame, int c)
{
    if (frame < LOSSY_FROM) {
        ++d->corrections_lossless[c];
        return;
    }
    ++d->corrections_lossy[c];
    if (c != 0) return;
    if (!d->burst_last || frame - d->burst_last > 10) d->burst_start = frame;
    d->burst_last = frame;
    if (frame - d->burst_start > d->longest_burst) d->longest_burst = frame - d->burst_start;
    if (frame >= MISPREDICT && frame < MISPREDICT + 120) d->mispredict_end = frame;
}

static ages_result client_frame(ages_cli_env* env, net_demo* d, int c)
{
    const ages_move_api* api = (const ages_move_api*)env->system.desc->api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const double unit = env->space->meters_per_unit;
    const ages_move_world world = d->client[c];
    const int64_t tick = env->frame;
    ages_move_net_packet in[QUEUE];
    packet* due[QUEUE];
    ages_move_world_stats stats;
    ages_move_sync_state states[PEERS], previous_before, previous_after;
    ages_transform transforms[PEERS];
    ages_move_present_packet present;
    ages_view view;
    uint32_t n, i;
    int64_t resim = AGES_MOVE_NO_TICK, t;
    int had_previous = 0;
    ages_result r;

    memset(in, 0, sizeof in);
    n = arrived(&d->down[c], env->frame, due, QUEUE);
    for (i = 0; i < n; ++i) {
        memset(&in[i], 0, sizeof in[i]);
        in[i].character = d->view[c][due[i]->about];
        in[i].data = due[i]->data;
        in[i].size = due[i]->size;
    }
    r = api->net_receive(ctx, world, in, n, &resim);
    if (r < 0) return r;
    for (i = 0; i < n; ++i) due[i]->due = -1.0;

    memset(&stats, 0, sizeof stats);
    stats.size = sizeof stats;
    stats.version = AGES_MOVE_WORLD_STATS_VERSION;
    r = api->world_stats(ctx, world, &stats);
    if (r < 0) return r;
    if (stats.corrections) note_correction(d, env->frame, c);

    if (c == 0 && d->has_shown)
        had_previous = api->history_read(ctx, d->view[0][0], tick - 1, &previous_before) == AGES_OK;
    if (resim != AGES_MOVE_NO_TICK) {
        r = api->resim_begin(ctx, world, resim);
        if (r < 0) return r;
        for (t = resim; t <= d->tick[c]; ++t) {
            r = run_tick(env, d, world, t, AGES_MOVE_TICK_RESIM);
            if (r < 0) return r;
            ++d->resim_ticks;
        }
    }
    if (had_previous) had_previous = api->history_read(ctx, d->view[0][0], tick - 1, &previous_after) == AGES_OK;

    r = press(env, d, c);
    if (r >= 0) r = run_tick(env, d, world, tick, 0);
    if (r < 0) return r;
    d->tick[c] = tick;

    {
        uint8_t bytes[AGES_MOVE_NET_MAX_INPUT_BYTES];
        uint32_t size = 0;
        memset(&view, 0, sizeof view);
        view.data = bytes;
        view.count = sizeof bytes;
        view.stride = 1;
        r = api->net_pack_inputs(ctx, d->view[c][c], 6, &view, &size);
        if (r < 0) return r;
        if (size > d->max_input_bytes) d->max_input_bytes = size;
        send(env, d, &d->up[c], (uint32_t)c, bytes, size);
    }

    memset(&view, 0, sizeof view);
    view.data = states;
    view.count = PEERS;
    view.stride = sizeof(states[0]);
    r = api->sync_states(ctx, world, &view);
    if (r < 0) return r;
    ages_cli_trace(env, states, sizeof states);

    memset(&view, 0, sizeof view);
    view.data = transforms;
    view.count = PEERS;
    view.stride = sizeof(transforms[0]);
    memset(&present, 0, sizeof present);
    present.world = world;
    present.alpha = 1.0f;
    present.frame_seconds = (float)TICK_SECONDS;
    present.transforms = &view;
    r = api->present_range(ctx, &present, 0, PEERS);
    if (r < 0) return r;
    ages_cli_trace(env, transforms, sizeof transforms);

    if (c == 0) {
        if (had_previous) {
            /* What the screen moved by, beyond what the character did. */
            const ages_vec3 p = transforms[0].pos, s = states[0].position, q = previous_after.position;
            const double x = (p.x - d->shown.x) - (s.x - q.x);
            const double y = (p.y - d->shown.y) - (s.y - q.y);
            const double z = (p.z - d->shown.z) - (s.z - q.z);
            const double step = sqrt(x * x + y * y + z * z) * unit * 100.0;
            if (env->frame < LOSSY_FROM) {
                if (step > d->max_step_lossless) d->max_step_lossless = step;
            } else if (step > d->max_step) {
                d->max_step = step;
            }
        }
        d->shown = transforms[0].pos;
        d->has_shown = 1;
    }
    return AGES_OK;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    net_demo* d = (net_demo*)state;
    ages_result r = server_frame(env, d);
    int c;
    for (c = 0; r >= 0 && c < CLIENTS; ++c) r = client_frame(env, d, c);
    ++d->frames;
    return r;
}

static void teardown(ages_cli_env* env, void* state)
{
    const net_demo* d = (const net_demo*)state;
    const uint32_t lossless = d->corrections_lossless[0] + d->corrections_lossless[1];
    (void)env;
    if (!d->frames) return;
    printf("move_net: %u frames, %u packets sent, %u lost, %u re-simulated ticks, "
           "largest owner state %u bytes, largest input packet %u bytes\n",
           d->frames, d->sent, d->lost, d->resim_ticks, d->max_owner_bytes, d->max_input_bytes);
    printf("%s move_net lossless: %u corrections in %u ticks, largest visual step beyond motion %.3f cm\n",
           lossless ? "AGES-FAIL" : "AGES-PASS", lossless, d->frames < LOSSY_FROM ? d->frames : LOSSY_FROM,
           d->max_step_lossless);
    if (d->frames > MISPREDICT + CONVERGE_TICKS) {
        const uint32_t took = d->mispredict_end ? d->mispredict_end - MISPREDICT : 0;
        const int ok = d->mispredict_end && took <= CONVERGE_TICKS && d->longest_burst <= CONVERGE_TICKS
            && d->max_step < 1.0;
        printf("%s move_net 5%% loss and a mispredict: corrections %u + %u, converged %u ticks after the mispredict, "
               "longest burst %u ticks, largest correction step %.3f cm/frame\n",
               ok ? "AGES-PASS" : "AGES-FAIL", d->corrections_lossy[0], d->corrections_lossy[1], took,
               d->longest_burst, d->max_step);
    }
}

const ages_cli_scenario ages_cli_scenario_move_net = {
    "move", 0, sizeof(net_demo), assets, setup, frame, teardown,
};
