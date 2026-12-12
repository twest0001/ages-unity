/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* net_arena: hero_arena over the in-process loopback. A server world and a
 * client world, 100 ms round trip with 5% loss. The client predicts hero 0;
 * the server drives hero 1 and the dummies and runs the game logic. Inputs and
 * game logic stop at NET_QUIET so the two worlds can settle.
 * Run it with: ages_host_cli swaptest ability_net <lib> <lib> --every 200.
 * AGES_NET_REJECT=3 makes the server refuse every third activation.
 * Also compiled into the net tests, so it stays valid C++. */
#include <stdlib.h>
#include <string.h>

#include "scenarios.h"

#include "ages/ages_ability.h"
#include "scenarios_ability_abilities_assets.h"
#include "../../systems/ability/tests/net_loopback.hpp"

#define NET_HEROES 2
#define NET_DUMMIES 20
#define NET_PROJECTILES 32
#define NET_QUIET 4400u
#define NET_FRAME_MS 33u
#define NET_DT (1.0f / 30.0f)

/* Asset ids, as cooked. */
#define NET_HERO_SCHEMA 3u
#define NET_DUMMY_SCHEMA 4u
#define NET_FIREBALL_HIT 12u
#define NET_BURNING 13u
#define NET_STUN 22u
#define NET_SHIELD_HELD 23u
#define NET_SHIELD_DROP 25u
#define NET_DUMMY_HIT 27u
#define NET_AB_FIREBALL 100u
#define NET_AB_STUN 103u
#define NET_AB_PANIC 106u
#define NET_INPUT_SHIELD 5

typedef struct net_projectile {
    uint32_t lands; /* frame, 0 = free */
    uint32_t effect;
    uint32_t hero;
    uint32_t dummy;
} net_projectile;

typedef struct net_state {
    uint32_t reject_every; /* set by tests before setup; else from AGES_NET_REJECT */
    uint32_t shots;
    ages_ab_world server, client;
    ages_ab_actor heroes[NET_HEROES]; /* server side */
    ages_ab_actor dummies[NET_DUMMIES];
    net_projectile flying[NET_PROJECTILES];
    /* What the client saw. */
    uint64_t caught_up, rejected, failed_rejected, cues_active, cues_removed;
    netlb link;
} net_state;

static const ages_ability_api* net_api(const ages_loader_binding* b) { return (const ages_ability_api*)b->api; }

/* B's cooked assets, with the attributes marked as replicated. */
static ages_result net_register(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    const ages_ability_api* api = net_api(target);
    size_t i;
    (void)env;
    (void)state;
    for (i = 0; i < sizeof hero_assets / sizeof hero_assets[0]; ++i) {
        const uint64_t size = hero_assets[i].size;
        const ages_ab_asset_header* header = (const ages_ab_asset_header*)hero_assets[i].words;
        uint64_t* copy;
        ages_result r;
        copy = (uint64_t*)malloc((size_t)((size + 7u) & ~(uint64_t)7u));
        if (!copy) return AGES_ERR_OUT_OF_MEMORY;
        memcpy(copy, hero_assets[i].words, (size_t)size);
        if (header->kind == AGES_AB_ASSET_SCHEMA) {
            ages_ab_schema* schema = (ages_ab_schema*)copy;
            ages_ab_attr_def* attrs = (ages_ab_attr_def*)((uint8_t*)copy + schema->attributes.offset);
            uint32_t k;
            for (k = 0; k < schema->attributes.count; ++k)
                if (!(attrs[k].flags & AGES_AB_ATTR_META)) attrs[k].flags |= AGES_AB_ATTR_REPLICATED;
        }
        r = api->asset_register(target->ctx, copy, size);
        free(copy);
        if (r != AGES_OK) return r;
    }
    return api->assets_link(target->ctx, 0);
}

static ages_result net_make_world(const ages_ability_api* api, ages_plugin_ctx* ctx, int32_t mode, ages_ab_world* out)
{
    ages_ab_world_desc world;
    memset(&world, 0, sizeof world);
    world.size = sizeof world;
    world.version = AGES_AB_WORLD_DESC_VERSION;
    world.net_mode = mode;
    world.flags = AGES_AB_WORLD_EVENTS_ALL_TAGS;
    world.seed = 7;
    return api->world_create(ctx, &world, out);
}

/* One actor in both worlds, under the same net id. */
static ages_result net_make_actor(const ages_ability_api* api, ages_plugin_ctx* ctx, net_state* s, uint64_t schema,
                                  uint64_t net_id, int owned, ages_ab_actor* out_server)
{
    ages_ab_actor_desc d;
    netlb_actor* a;
    ages_result r;
    if (s->link.actor_count >= NETLB_ACTORS) return AGES_ERR_INVALID_ARG;
    a = &s->link.actors[s->link.actor_count];
    memset(&d, 0, sizeof d);
    d.schema = schema;
    d.level = 3.0f;
    d.user = net_id;
    d.net_id = net_id;
    d.owner_peer = owned ? NETLB_PEER : 0u;
    d.net_role = AGES_AB_ROLE_AUTHORITY;
    r = api->actors_create(ctx, s->server, &d, 1, &a->server);
    if (r < 0) return r;
    d.owner_peer = 0;
    d.net_role = owned ? AGES_AB_ROLE_AUTONOMOUS : AGES_AB_ROLE_SIMULATED;
    r = api->actors_create(ctx, s->client, &d, 1, &a->client);
    if (r < 0) return r;
    a->net_id = net_id;
    a->owned = owned;
    ++s->link.actor_count;
    *out_server = a->server;
    return AGES_OK;
}

static ages_result net_setup(ages_cli_env* env, void* state)
{
    net_state* s = (net_state*)state;
    const ages_ability_api* api = net_api(&env->system);
    ages_plugin_ctx* ctx = env->system.ctx;
    const uint32_t reject = s->reject_every;
    const char* option = getenv("AGES_NET_REJECT");
    ages_ab_grant_desc grant;
    ages_ab_grant granted;
    ages_result r;
    int h, i;

    netlb_init(&s->link, 7, 100, 10, 50);
    s->link.reject_every = reject ? reject : option ? (uint32_t)atoi(option) : 0u;
    r = net_make_world(api, ctx, AGES_AB_NET_SERVER, &s->server);
    if (r >= 0) r = net_make_world(api, ctx, AGES_AB_NET_CLIENT, &s->client);
    if (r < 0) return r;
    for (h = 0; h < NET_HEROES; ++h) {
        r = net_make_actor(api, ctx, s, NET_HERO_SCHEMA, 1u + (uint64_t)h, h == 0, &s->heroes[h]);
        if (r < 0) return r;
    }
    for (i = 0; i < NET_DUMMIES; ++i) {
        r = net_make_actor(api, ctx, s, NET_DUMMY_SCHEMA, 100u + (uint64_t)i, 0, &s->dummies[i]);
        if (r < 0) return r;
    }

    memset(&grant, 0, sizeof grant);
    for (h = 0; h < NET_HEROES; ++h) {
        /* Fireball, Heal, Haste, Stun, Shield on inputs 1..5; Regen is passive. */
        for (i = 0; i < 6; ++i) {
            grant.actor = s->heroes[h];
            grant.def = NET_AB_FIREBALL + (uint32_t)i;
            grant.level = h == 0 ? 1.0f : 3.0f;
            grant.input_id = i < 5 ? i + 1 : -1;
            r = api->abilities_grant(ctx, s->server, &grant, 1, &granted);
            if (r < 0) return r;
        }
    }
    for (i = 0; i < NET_DUMMIES; ++i) {
        grant.actor = s->dummies[i];
        grant.def = NET_AB_PANIC;
        grant.level = 1.0f;
        grant.input_id = -1;
        r = api->abilities_grant(ctx, s->server, &grant, 1, &granted);
        if (r < 0) return r;
    }
    return AGES_OK;
}

static ages_result net_apply(ages_cli_env* env, net_state* s, uint32_t effect, ages_ab_actor source,
                             ages_ab_actor target)
{
    ages_ab_effect_spec spec;
    ages_ab_apply_result result;
    memset(&spec, 0, sizeof spec);
    spec.def = effect;
    spec.source = source;
    spec.target = target;
    spec.level = 1.0f;
    spec.ability_level = 1.0f;
    return net_api(&env->system)->effects_apply(env->system.ctx, s->server, &spec, 1, &result);
}

static void net_launch(net_state* s, uint32_t lands, uint32_t effect, uint32_t hero)
{
    int i;
    for (i = 0; i < NET_PROJECTILES; ++i)
        if (!s->flying[i].lands) {
            s->flying[i].lands = lands;
            s->flying[i].effect = effect;
            s->flying[i].hero = hero;
            s->flying[i].dummy = (s->shots++ / 3u) % NET_DUMMIES; /* three shots each, so burns stack */
            return;
        }
}

static int net_hero_index(const net_state* s, ages_ab_actor a)
{
    int h;
    for (h = 0; h < NET_HEROES; ++h)
        if (s->heroes[h].id == a.id) return h;
    return -1;
}

/* The server's game code. */
static ages_result net_server_events(ages_cli_env* env, net_state* s, int quiet)
{
    const ages_ability_api* api = net_api(&env->system);
    ages_plugin_ctx* ctx = env->system.ctx;
    uint64_t at = 0;
    for (;;) {
        const ages_ab_event* events = NULL;
        uint64_t count = 0;
        ages_ab_event e;
        int h;
        const ages_result r = api->events_get(ctx, s->server, &events, &count);
        if (r < 0) return r;
        if (at >= count) return api->events_consume(ctx, s->server, count);
        e = events[at++];
        ages_cli_trace(env, &e, sizeof e);
        h = net_hero_index(s, e.actor);
        if (h < 0) continue;
        if (e.kind == AGES_AB_EV_ABILITY_ACTIVATED && e.asset == NET_AB_FIREBALL && !quiet) {
            net_launch(s, env->frame + 9, NET_FIREBALL_HIT, (uint32_t)h);
        } else if (e.kind == AGES_AB_EV_ABILITY_ACTIVATED && e.asset == NET_AB_STUN && !quiet) {
            net_launch(s, env->frame + 4, NET_STUN, (uint32_t)h);
        } else if (e.kind == AGES_AB_EV_INPUT && e.i0 == NET_INPUT_SHIELD && !e.i1) {
            ages_ab_activation activation;
            ages_ab_effect_filter held;
            uint32_t removed = 0;
            activation.id = e.handle;
            memset(&held, 0, sizeof held);
            held.def = NET_SHIELD_HELD;
            api->abilities_end(ctx, s->server, &activation, 1, 0);
            api->effects_remove_matching(ctx, s->server, e.actor, &held, -1, &removed);
            net_apply(env, s, NET_SHIELD_DROP, e.actor, e.actor);
        }
    }
}

static ages_result net_client_events(ages_cli_env* env, net_state* s)
{
    const ages_ability_api* api = net_api(&env->system);
    ages_plugin_ctx* ctx = env->system.ctx;
    const ages_ab_event* events = NULL;
    uint64_t count = 0, i;
    const ages_result r = api->events_get(ctx, s->client, &events, &count);
    if (r < 0) return r;
    for (i = 0; i < count; ++i) {
        const ages_ab_event* e = &events[i];
        ages_cli_trace(env, e, sizeof *e);
        if (e->kind == AGES_AB_EV_PREDICTION) {
            if (e->i1) ++s->caught_up;
            else ++s->rejected;
        } else if (e->kind == AGES_AB_EV_ABILITY_FAILED && e->i0 == AGES_AB_ACT_FAILED_REJECTED) {
            ++s->failed_rejected;
        }
    }
    return api->events_consume(ctx, s->client, count);
}

/* Heroes below 100 health and fallen dummies are restored. */
static void net_revive(ages_cli_env* env, net_state* s, ages_ab_actor a, float below, float to)
{
    const ages_ability_api* api = net_api(&env->system);
    ages_ab_attr_ref ref;
    ages_ab_attr_write write;
    float health = 0.0f;
    ref.actor = a;
    ref.attribute = ages_name_id("Health");
    ref._pad0 = 0;
    if (api->attributes_read(env->system.ctx, s->server, &ref, 1, &health, NULL) != AGES_OK) return;
    ages_cli_trace(env, &health, sizeof health);
    if (health > below) return;
    write.actor = a;
    write.attribute = ref.attribute;
    write.value = to;
    api->attributes_set_base(env->system.ctx, s->server, &write, 1);
}

static void net_input(ages_ab_input* in, uint32_t* n, ages_ab_actor actor, int32_t id, int32_t pressed)
{
    in[*n].actor = actor;
    in[*n].input_id = id;
    in[*n].pressed = pressed;
    ++*n;
}

static ages_result net_inputs(ages_cli_env* env, ages_ab_world world, ages_ab_actor a, uint32_t k)
{
    const uint32_t f = env->frame;
    ages_ab_input inputs[8];
    uint32_t n = 0;
    if (f % 45 == 5 + k * 7) net_input(inputs, &n, a, 1, 1);
    if (f % 90 == 20 + k * 11) net_input(inputs, &n, a, 2, 1);
    if (f % 150 == 40 + k) net_input(inputs, &n, a, 3, 1);
    if (f % 210 == 60 + k * 13) net_input(inputs, &n, a, 4, 1);
    if (f % 120 == 70 + k * 3) net_input(inputs, &n, a, NET_INPUT_SHIELD, 1);
    if (f % 120 == 110 + k * 3) net_input(inputs, &n, a, NET_INPUT_SHIELD, 0);
    return n ? net_api(&env->system)->inputs_send(env->system.ctx, world, inputs, n) : AGES_OK;
}

static ages_result net_step(const ages_ability_api* api, ages_plugin_ctx* ctx, ages_ab_world world)
{
    uint32_t ranges = 0;
    ages_result r = api->frame_begin(ctx, world, NET_DT, &ranges);
    if (r >= 0 && ranges) r = api->frame_advance_range(ctx, world, 0, ranges, 0);
    if (r >= 0) r = api->frame_end(ctx, world);
    return r;
}

static ages_result net_frame(ages_cli_env* env, void* state)
{
    net_state* s = (net_state*)state;
    const ages_ability_api* api = net_api(&env->system);
    ages_plugin_ctx* ctx = env->system.ctx;
    const uint32_t f = env->frame;
    const uint64_t now = (uint64_t)f * NET_FRAME_MS;
    const int quiet = f >= NET_QUIET;
    uint32_t i;
    ages_result r;
    int h;

    netlb_deliver(&s->link, api, ctx, s->server, ctx, s->client, now);
    if (!quiet) {
        r = net_inputs(env, s->client, s->link.actors[0].client, 0);
        if (r >= 0) r = net_inputs(env, s->server, s->heroes[1], 1);
        if (r < 0) return r;
    }
    for (i = 0; i < NET_PROJECTILES; ++i) {
        const net_projectile p = s->flying[i];
        if (!p.lands || p.lands > f) continue;
        s->flying[i].lands = 0;
        r = net_apply(env, s, p.effect, s->heroes[p.hero], s->dummies[p.dummy]);
        if (r >= 0 && p.effect == NET_FIREBALL_HIT)
            r = net_apply(env, s, NET_BURNING, s->heroes[p.hero], s->dummies[p.dummy]);
        if (r < 0) return r;
    }
    if (!quiet) {
        r = AGES_OK;
        if (f % 10 == 9)
            r = net_apply(env, s, NET_DUMMY_HIT, s->dummies[(f / 10) % NET_DUMMIES], s->heroes[(f / 10) % NET_HEROES]);
        if (r >= 0 && f % 400 == 399) r = net_apply(env, s, NET_STUN, s->dummies[0], s->heroes[(f / 400) % NET_HEROES]);
        if (r >= 0 && f % 500 == 250)
            r = net_apply(env, s, NET_BURNING, s->dummies[1], s->heroes[(f / 500) % NET_HEROES]);
        if (r < 0) return r;
    }

    r = net_step(api, ctx, s->server);
    if (r >= 0) r = net_step(api, ctx, s->client);
    if (r >= 0) r = net_server_events(env, s, quiet);
    if (r >= 0) r = net_client_events(env, s);
    if (r < 0) return r;
    for (h = 0; h < NET_HEROES; ++h) net_revive(env, s, s->heroes[h], 100.0f, 500.0f);
    for (h = 0; h < NET_DUMMIES; ++h) net_revive(env, s, s->dummies[h], 0.0f, 200.0f);

    netlb_collect(&s->link, api, ctx, s->client, 1, now);
    netlb_collect(&s->link, api, ctx, s->server, 0, now);
    netlb_snapshot(&s->link, api, ctx, s->server, now);
    ages_cli_trace(env, &s->link.stats, sizeof s->link.stats);
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_ability_net = {
    "ability", NULL, sizeof(net_state), net_register, net_setup, net_frame, NULL,
};
