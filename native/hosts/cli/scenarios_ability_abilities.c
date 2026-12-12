/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* hero_arena: two heroes against twenty dummies, driven by scripted inputs.
 * The host does what a game would: projectiles land a few frames after the
 * ability starts, the held shield drops on release, the fallen get back up.
 * Run it with: ages_host_cli swaptest ability_abilities <lib> <lib> --every 50.
 * Also compiled into the abl_hero_arena test, so it stays valid C++. */
#include <string.h>

#include "scenarios.h"

#include "ages/ages_ability.h"
#include "scenarios_ability_abilities_assets.h"

#define HERO_COUNT 2
#define DUMMY_COUNT 20
#define PROJECTILES 32
#define HERO_DT (1.0f / 30.0f)

/* Asset ids, as cooked. */
#define HERO_SCHEMA 3u
#define DUMMY_SCHEMA 4u
#define FX_FIREBALL_HIT 12u
#define FX_BURNING 13u
#define FX_STUN 22u
#define FX_SHIELD_HELD 23u
#define FX_SHIELD_DROP 25u
#define FX_DUMMY_HIT 27u
#define AB_FIREBALL 100u
#define AB_STUN 103u
#define AB_SHIELD 104u
#define AB_PANIC 106u

#define INPUT_SHIELD 5

typedef struct hero_projectile {
    uint32_t lands;   /* frame, 0 = free */
    uint32_t effect;
    uint32_t hero;
    uint32_t dummy;
} hero_projectile;

typedef struct hero_state {
    uint32_t splits;  /* ranges the frame is cut into; 0 = 4 (tests set it) */
    uint32_t shots;   /* picks the next target */
    ages_ab_world world;
    ages_ab_actor heroes[HERO_COUNT];
    ages_ab_actor dummies[DUMMY_COUNT];
    hero_projectile flying[PROJECTILES];
} hero_state;

static const ages_ability_api* hero_api(const ages_loader_binding* b) { return (const ages_ability_api*)b->api; }

static ages_result hero_register(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    const ages_ability_api* api = hero_api(target);
    size_t i;
    (void)env;
    (void)state;
    for (i = 0; i < sizeof hero_assets / sizeof hero_assets[0]; ++i) {
        const ages_result r = api->asset_register(target->ctx, hero_assets[i].words, hero_assets[i].size);
        if (r != AGES_OK) return r;
    }
    return api->assets_link(target->ctx, 0);
}

static ages_result hero_setup(ages_cli_env* env, void* state)
{
    hero_state* s = (hero_state*)state;
    const ages_ability_api* api = hero_api(&env->system);
    ages_plugin_ctx* ctx = env->system.ctx;
    ages_ab_world_desc world;
    ages_ab_actor_desc actor;
    ages_ab_grant_desc grant;
    ages_ab_grant granted;
    ages_result r;
    int h, i;

    memset(&world, 0, sizeof world);
    world.size = sizeof world;
    world.version = AGES_AB_WORLD_DESC_VERSION;
    world.flags = AGES_AB_WORLD_EVENTS_ALL_TAGS;
    world.seed = 7;
    r = api->world_create(ctx, &world, &s->world);
    if (r < 0) return r;

    memset(&actor, 0, sizeof actor);
    actor.level = 3.0f;
    for (h = 0; h < HERO_COUNT; ++h) {
        actor.schema = HERO_SCHEMA;
        actor.user = 1000u + (uint32_t)h;
        r = api->actors_create(ctx, s->world, &actor, 1, &s->heroes[h]);
        if (r < 0) return r;
    }
    for (i = 0; i < DUMMY_COUNT; ++i) {
        actor.schema = DUMMY_SCHEMA;
        actor.user = 2000u + (uint32_t)i;
        r = api->actors_create(ctx, s->world, &actor, 1, &s->dummies[i]);
        if (r < 0) return r;
    }

    memset(&grant, 0, sizeof grant);
    grant.level = 1.0f;
    for (h = 0; h < HERO_COUNT; ++h) {
        /* Fireball, Heal, Haste, Stun, Shield on inputs 1..5; Regen is passive. */
        for (i = 0; i < 6; ++i) {
            grant.actor = s->heroes[h];
            grant.def = AB_FIREBALL + (uint32_t)i;
            grant.level = h == 0 ? 1.0f : 3.0f;
            grant.input_id = i < 5 ? i + 1 : -1;
            r = api->abilities_grant(ctx, s->world, &grant, 1, &granted);
            if (r < 0) return r;
        }
    }
    for (i = 0; i < DUMMY_COUNT; ++i) {
        grant.actor = s->dummies[i];
        grant.def = AB_PANIC;
        grant.level = 1.0f;
        grant.input_id = -1;
        r = api->abilities_grant(ctx, s->world, &grant, 1, &granted);
        if (r < 0) return r;
    }
    return AGES_OK;
}

static ages_result hero_apply(ages_cli_env* env, hero_state* s, uint32_t effect, ages_ab_actor source,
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
    return hero_api(&env->system)->effects_apply(env->system.ctx, s->world, &spec, 1, &result);
}

static void hero_input(ages_ab_input* in, uint32_t* n, ages_ab_actor actor, int32_t id, int32_t pressed)
{
    in[*n].actor = actor;
    in[*n].input_id = id;
    in[*n].pressed = pressed;
    ++*n;
}

static void hero_launch(hero_state* s, uint32_t lands, uint32_t effect, uint32_t hero)
{
    int i;
    for (i = 0; i < PROJECTILES; ++i)
        if (!s->flying[i].lands) {
            s->flying[i].lands = lands;
            s->flying[i].effect = effect;
            s->flying[i].hero = hero;
            s->flying[i].dummy = (s->shots++ / 3u) % DUMMY_COUNT; /* three shots each, so burns stack */
            return;
        }
}

static int hero_index(const hero_state* s, ages_ab_actor a)
{
    int h;
    for (h = 0; h < HERO_COUNT; ++h)
        if (s->heroes[h].id == a.id) return h;
    return -1;
}

/* React to what happened, as game code does with the event queue. */
static ages_result hero_events(ages_cli_env* env, hero_state* s)
{
    const ages_ability_api* api = hero_api(&env->system);
    ages_plugin_ctx* ctx = env->system.ctx;
    uint64_t at = 0;
    for (;;) {
        const ages_ab_event* events = NULL;
        uint64_t count = 0;
        ages_ab_event e;
        int h;
        /* Fetched again each time: reacting appends to the queue and may move it. */
        const ages_result r = api->events_get(ctx, s->world, &events, &count);
        if (r < 0) return r;
        if (at >= count) return api->events_consume(ctx, s->world, count);
        e = events[at++];
        ages_cli_trace(env, &e, sizeof e);
        h = hero_index(s, e.actor);
        if (h < 0) continue;
        if (e.kind == AGES_AB_EV_ABILITY_ACTIVATED && e.asset == AB_FIREBALL) {
            hero_launch(s, env->frame + 9, FX_FIREBALL_HIT, (uint32_t)h);
        } else if (e.kind == AGES_AB_EV_ABILITY_ACTIVATED && e.asset == AB_STUN) {
            hero_launch(s, env->frame + 4, FX_STUN, (uint32_t)h);
        } else if (e.kind == AGES_AB_EV_INPUT && e.i0 == INPUT_SHIELD && !e.i1) {
            ages_ab_activation activation;
            ages_ab_effect_filter held;
            uint32_t removed = 0;
            activation.id = e.handle;
            memset(&held, 0, sizeof held);
            held.def = FX_SHIELD_HELD;
            api->abilities_end(ctx, s->world, &activation, 1, 0);
            api->effects_remove_matching(ctx, s->world, e.actor, &held, -1, &removed);
            hero_apply(env, s, FX_SHIELD_DROP, e.actor, e.actor);
        }
    }
}

/* Heroes below 100 health and fallen dummies are restored. */
static void hero_revive(ages_cli_env* env, hero_state* s, ages_ab_actor a, float below, float to)
{
    const ages_ability_api* api = hero_api(&env->system);
    ages_ab_attr_ref ref;
    ages_ab_attr_write write;
    float health = 0.0f;
    ref.actor = a;
    ref.attribute = ages_name_id("Health");
    ref._pad0 = 0;
    if (api->attributes_read(env->system.ctx, s->world, &ref, 1, &health, NULL) != AGES_OK) return;
    ages_cli_trace(env, &health, sizeof health);
    if (health > below) return;
    write.actor = a;
    write.attribute = ref.attribute;
    write.value = to;
    api->attributes_set_base(env->system.ctx, s->world, &write, 1);
}

static ages_result hero_frame(ages_cli_env* env, void* state)
{
    hero_state* s = (hero_state*)state;
    const ages_ability_api* api = hero_api(&env->system);
    ages_plugin_ctx* ctx = env->system.ctx;
    const uint32_t f = env->frame, splits = s->splits ? s->splits : 4;
    ages_ab_input inputs[HERO_COUNT * 6];
    uint32_t n = 0, ranges = 0, i;
    ages_result r;
    int h;

    for (h = 0; h < HERO_COUNT; ++h) {
        const uint32_t k = (uint32_t)h;
        const ages_ab_actor a = s->heroes[h];
        if (f % 45 == 5 + k * 7) hero_input(inputs, &n, a, 1, 1);
        if (f % 90 == 20 + k * 11) hero_input(inputs, &n, a, 2, 1);
        if (f % 150 == 40 + k) hero_input(inputs, &n, a, 3, 1);
        if (f % 210 == 60 + k * 13) hero_input(inputs, &n, a, 4, 1);
        if (f % 120 == 70 + k * 3) hero_input(inputs, &n, a, INPUT_SHIELD, 1);
        if (f % 120 == 110 + k * 3) hero_input(inputs, &n, a, INPUT_SHIELD, 0);
    }
    if (n) {
        r = api->inputs_send(ctx, s->world, inputs, n);
        if (r < 0) return r;
    }

    for (i = 0; i < PROJECTILES; ++i) {
        const hero_projectile p = s->flying[i];
        if (!p.lands || p.lands > f) continue;
        s->flying[i].lands = 0;
        r = hero_apply(env, s, p.effect, s->heroes[p.hero], s->dummies[p.dummy]);
        if (r < 0) return r;
        if (p.effect == FX_FIREBALL_HIT) {
            r = hero_apply(env, s, FX_BURNING, s->heroes[p.hero], s->dummies[p.dummy]);
            if (r < 0) return r;
        }
    }
    if (f % 10 == 9) {
        r = hero_apply(env, s, FX_DUMMY_HIT, s->dummies[(f / 10) % DUMMY_COUNT], s->heroes[(f / 10) % HERO_COUNT]);
        if (r < 0) return r;
    }
    if (f % 400 == 399) {
        r = hero_apply(env, s, FX_STUN, s->dummies[0], s->heroes[(f / 400) % HERO_COUNT]);
        if (r < 0) return r;
    }
    /* A hero sets itself alight now and then, which stops its regeneration. */
    if (f % 500 == 250) {
        r = hero_apply(env, s, FX_BURNING, s->dummies[1], s->heroes[(f / 500) % HERO_COUNT]);
        if (r < 0) return r;
    }

    r = api->frame_begin(ctx, s->world, HERO_DT, &ranges);
    if (r < 0) return r;
    for (i = 0; i < splits; ++i) {
        const uint32_t begin = (uint32_t)((uint64_t)ranges * i / splits);
        const uint32_t end = (uint32_t)((uint64_t)ranges * (i + 1) / splits);
        if (begin == end) continue;
        r = api->frame_advance_range(ctx, s->world, begin, end, 0);
        if (r < 0) return r;
    }
    r = api->frame_end(ctx, s->world);
    if (r < 0) return r;

    r = hero_events(env, s);
    if (r < 0) return r;
    for (h = 0; h < HERO_COUNT; ++h) hero_revive(env, s, s->heroes[h], 100.0f, 500.0f);
    for (h = 0; h < DUMMY_COUNT; ++h) hero_revive(env, s, s->dummies[h], 0.0f, 200.0f);
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_ability_abilities = {
    "ability", NULL, sizeof(hero_state), hero_register, hero_setup, hero_frame, NULL,
};
