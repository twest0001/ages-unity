/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* A deterministic in-process network between one SERVER world and one CLIENT
 * world: latency, jitter and loss with retransmit, driven by a seed. Messages
 * arrive in the order sent (they are "reliable ordered" in the model); state
 * snapshots may overtake each other, as separate named messages can.
 *
 * Plain C (despite the name): the net_arena scenario compiles it as C and the
 * tests as C++. Every buffer is inline, so the whole link survives a hot swap
 * in the host's scenario state. */
#ifndef AGES_AB_NET_LOOPBACK_HPP
#define AGES_AB_NET_LOOPBACK_HPP

#include <string.h>

#include "ages/ages_ability.h"

#define NETLB_PEER 1u /* the one client */
#define NETLB_MSGS 512
#define NETLB_BLOBS 192
#define NETLB_BLOB_SIZE 8192
#define NETLB_ACTORS 64

typedef struct netlb_msg {
    uint64_t due_ms;
    int32_t used;
    int32_t to_server;
    uint64_t order;
    ages_ab_net_msg msg;
} netlb_msg;

typedef struct netlb_blob {
    uint64_t due_ms;
    uint64_t order;
    int32_t used;
    uint32_t actor; /* index into netlb.actors */
    uint32_t size;
    uint32_t _pad0;
    uint8_t data[NETLB_BLOB_SIZE];
} netlb_blob;

/* One actor as both worlds know it. */
typedef struct netlb_actor {
    uint64_t net_id;
    ages_ab_actor server;
    ages_ab_actor client;
    int32_t owned; /* by the client: OWNER snapshots, AUTONOMOUS there */
    int32_t _pad0;
} netlb_actor;

typedef struct netlb_stats {
    uint64_t snapshots[2]; /* by AGES_AB_AUDIENCE_* */
    uint64_t bytes[2];
    uint64_t max_bytes[2];
    uint64_t messages;
    uint64_t lost;      /* transmissions that had to be repeated */
    uint64_t overflow;  /* items the fixed queues could not hold */
    uint64_t errors;    /* API calls that failed */
    uint64_t try_activate;
    uint64_t forced_rejects;
} netlb_stats;

typedef struct netlb {
    uint64_t rng;
    uint64_t order;
    uint64_t last_due[2]; /* per direction: messages never overtake */
    uint64_t watermark;   /* net_dirty_actors */
    uint32_t one_way_ms;
    uint32_t jitter_ms;
    uint32_t loss_permille;
    uint32_t reject_every; /* the server refuses every Nth TRY_ACTIVATE; 0 = never */
    uint32_t actor_count;
    uint32_t _pad0;
    netlb_actor actors[NETLB_ACTORS];
    netlb_msg msgs[NETLB_MSGS];
    netlb_blob blobs[NETLB_BLOBS];
    netlb_stats stats;
} netlb;

static inline void netlb_init(netlb* n, uint64_t seed, uint32_t rtt_ms, uint32_t jitter_ms, uint32_t loss_permille)
{
    memset(n, 0, sizeof *n);
    n->rng = seed * 0x9E3779B97F4A7C15ull + 1u;
    n->one_way_ms = rtt_ms / 2u;
    n->jitter_ms = jitter_ms;
    n->loss_permille = loss_permille;
}

static inline uint32_t netlb_rand(netlb* n, uint32_t below)
{
    n->rng ^= n->rng << 13;
    n->rng ^= n->rng >> 7;
    n->rng ^= n->rng << 17;
    return below ? (uint32_t)((n->rng >> 16) % below) : 0u;
}

/* When something sent now arrives: each lost copy costs a retransmit timeout. */
static inline uint64_t netlb_arrival(netlb* n, uint64_t now_ms)
{
    uint64_t due = now_ms + n->one_way_ms + netlb_rand(n, n->jitter_ms + 1u);
    int tries = 0;
    while (tries++ < 8 && netlb_rand(n, 1000u) < n->loss_permille) {
        due += 2u * n->one_way_ms + 33u;
        ++n->stats.lost;
    }
    return due;
}

/* Move a world's outbox into the link. */
static inline void netlb_collect(netlb* n, const ages_ability_api* api, ages_plugin_ctx* ctx, ages_ab_world world,
                                 int to_server, uint64_t now_ms)
{
    const ages_ab_net_msg* msgs = 0;
    uint64_t count = 0, i;
    int slot = 0;
    if (api->net_outbox_get(ctx, world, &msgs, &count) != AGES_OK) {
        ++n->stats.errors;
        return;
    }
    for (i = 0; i < count; ++i) {
        netlb_msg* m;
        uint64_t due;
        while (slot < NETLB_MSGS && n->msgs[slot].used) ++slot;
        if (slot == NETLB_MSGS) {
            ++n->stats.overflow;
            continue;
        }
        m = &n->msgs[slot];
        due = netlb_arrival(n, now_ms);
        if (due < n->last_due[to_server]) due = n->last_due[to_server];
        n->last_due[to_server] = due;
        m->used = 1;
        m->due_ms = due;
        m->order = ++n->order;
        m->to_server = to_server;
        m->msg = msgs[i];
        ++n->stats.messages;
    }
    if (api->net_outbox_consume(ctx, world, count) != AGES_OK) ++n->stats.errors;
}

typedef struct netlb_sink {
    netlb_blob* blob;
    int failed;
} netlb_sink;

static ages_result AGES_CALL netlb_write(void* user, const void* data, uint64_t size)
{
    netlb_sink* s = (netlb_sink*)user;
    if (size > (uint64_t)(NETLB_BLOB_SIZE - s->blob->size)) {
        s->failed = 1;
        return AGES_ERR_BUFFER_TOO_SMALL;
    }
    memcpy(s->blob->data + s->blob->size, data, (size_t)size);
    s->blob->size += (uint32_t)size;
    return AGES_OK;
}

static inline void netlb_send_actor(netlb* n, const ages_ability_api* api, ages_plugin_ctx* ctx, ages_ab_world server,
                                    uint32_t index, uint64_t now_ms)
{
    const netlb_actor* a = &n->actors[index];
    const int32_t audience = a->owned ? AGES_AB_AUDIENCE_OWNER : AGES_AB_AUDIENCE_PROXY;
    ages_writer writer;
    netlb_sink sink;
    int slot = 0;
    while (slot < NETLB_BLOBS && n->blobs[slot].used) ++slot;
    if (slot == NETLB_BLOBS) {
        ++n->stats.overflow;
        return;
    }
    sink.blob = &n->blobs[slot];
    sink.failed = 0;
    sink.blob->size = 0;
    writer.user = &sink;
    writer.write = netlb_write;
    if (api->net_write_actor(ctx, server, a->server, audience, &writer) != AGES_OK || sink.failed) {
        ++n->stats.errors;
        return;
    }
    sink.blob->used = 1;
    sink.blob->actor = index;
    sink.blob->due_ms = netlb_arrival(n, now_ms);
    sink.blob->order = ++n->order;
    ++n->stats.snapshots[audience];
    n->stats.bytes[audience] += sink.blob->size;
    if (sink.blob->size > n->stats.max_bytes[audience]) n->stats.max_bytes[audience] = sink.blob->size;
}

/* Snapshot every actor that changed since the last call. */
static inline void netlb_snapshot(netlb* n, const ages_ability_api* api, ages_plugin_ctx* ctx, ages_ab_world server,
                                  uint64_t now_ms)
{
    ages_ab_actor dirty[NETLB_ACTORS];
    uint32_t count = 0, i, k;
    uint64_t seq = n->watermark;
    if (api->net_dirty_actors(ctx, server, n->watermark, dirty, NETLB_ACTORS, &count, &seq) != AGES_OK) {
        ++n->stats.errors;
        return;
    }
    n->watermark = seq;
    for (i = 0; i < count; ++i)
        for (k = 0; k < n->actor_count; ++k)
            if (n->actors[k].server.id == dirty[i].id) netlb_send_actor(n, api, ctx, server, k, now_ms);
}

static inline void netlb_receive_server(netlb* n, const ages_ability_api* api, ages_plugin_ctx* ctx,
                                        ages_ab_world server, const ages_ab_net_msg* msg)
{
    uint32_t k;
    ages_ab_actor target;
    int refuse = 0;
    target.id = 0;
    if (msg->kind == AGES_AB_MSG_TRY_ACTIVATE) {
        ++n->stats.try_activate;
        if (n->reject_every && n->stats.try_activate % n->reject_every == 0) {
            for (k = 0; k < n->actor_count; ++k)
                if (n->actors[k].net_id == msg->actor_net_id) target = n->actors[k].server;
            refuse = target.id != 0;
        }
    }
    /* A real server-side refusal: activation is inhibited while it handles this one. */
    if (refuse) {
        ++n->stats.forced_rejects;
        api->activation_inhibit(ctx, server, target, 1);
    }
    if (api->net_receive(ctx, server, NETLB_PEER, msg, 1) != AGES_OK) ++n->stats.errors;
    if (refuse) api->activation_inhibit(ctx, server, target, 0);
}

/* Hand over everything that has arrived by `now_ms`, in arrival order. */
static inline void netlb_deliver(netlb* n, const ages_ability_api* api, ages_plugin_ctx* server_ctx,
                                 ages_ab_world server, ages_plugin_ctx* client_ctx, ages_ab_world client,
                                 uint64_t now_ms)
{
    for (;;) {
        int msg = -1, blob = -1, i;
        for (i = 0; i < NETLB_MSGS; ++i)
            if (n->msgs[i].used && n->msgs[i].due_ms <= now_ms &&
                (msg < 0 || n->msgs[i].due_ms < n->msgs[msg].due_ms ||
                 (n->msgs[i].due_ms == n->msgs[msg].due_ms && n->msgs[i].order < n->msgs[msg].order)))
                msg = i;
        for (i = 0; i < NETLB_BLOBS; ++i)
            if (n->blobs[i].used && n->blobs[i].due_ms <= now_ms &&
                (blob < 0 || n->blobs[i].due_ms < n->blobs[blob].due_ms ||
                 (n->blobs[i].due_ms == n->blobs[blob].due_ms && n->blobs[i].order < n->blobs[blob].order)))
                blob = i;
        if (msg < 0 && blob < 0) return;
        if (blob < 0 || (msg >= 0 && n->msgs[msg].due_ms <= n->blobs[blob].due_ms)) {
            const ages_ab_net_msg m = n->msgs[msg].msg;
            n->msgs[msg].used = 0;
            if (n->msgs[msg].to_server) netlb_receive_server(n, api, server_ctx, server, &m);
            else if (api->net_receive(client_ctx, client, 0, &m, 1) != AGES_OK) ++n->stats.errors;
        } else {
            const netlb_blob* b = &n->blobs[blob];
            if (api->net_read_actor(client_ctx, client, n->actors[b->actor].client, b->data, b->size) != AGES_OK)
                ++n->stats.errors;
            n->blobs[blob].used = 0;
        }
    }
}

static inline int netlb_idle(const netlb* n)
{
    int i;
    for (i = 0; i < NETLB_MSGS; ++i)
        if (n->msgs[i].used) return 0;
    for (i = 0; i < NETLB_BLOBS; ++i)
        if (n->blobs[i].used) return 0;
    return 1;
}

/* Attributes of every actor that differ between the worlds. */
static inline uint32_t netlb_mismatches(const netlb* n, const ages_ability_api* api, ages_plugin_ctx* server_ctx,
                                        ages_ab_world server, ages_plugin_ctx* client_ctx, ages_ab_world client, const uint32_t* attributes,
                                        uint32_t attribute_count, float tolerance)
{
    uint32_t k, i, bad = 0;
    for (k = 0; k < n->actor_count; ++k)
        for (i = 0; i < attribute_count; ++i) {
            ages_ab_attr_ref ref;
            float s = 0.0f, c = 0.0f;
            memset(&ref, 0, sizeof ref);
            ref.actor = n->actors[k].server;
            ref.attribute = attributes[i];
            if (api->attributes_read(server_ctx, server, &ref, 1, &s, 0) != AGES_OK) continue;
            ref.actor = n->actors[k].client;
            if (api->attributes_read(client_ctx, client, &ref, 1, &c, 0) != AGES_OK) {
                ++bad;
                continue;
            }
            if (s != s && c != c) continue; /* not in this schema */
            if (!(s - c <= tolerance && c - s <= tolerance)) ++bad;
        }
    return bad;
}

#endif
