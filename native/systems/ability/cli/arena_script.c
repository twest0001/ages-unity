/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* What happens in the arena. All randomness is the host's own LCG, so a run is
 * a pure function of the frame number and the system under test. */
#include <string.h>

#include "arena.h"

static uint32_t roll(ages_ab_arena* a, uint32_t n)
{
    a->lcg = a->lcg * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(((a->lcg >> 32) * n) >> 32);
}

static ages_result spawn(ages_ab_arena* a, const ages_ability_api* api, ages_plugin_ctx* ctx, uint32_t slot)
{
    ages_ab_actor_desc d;
    memset(&d, 0, sizeof d);
    d.schema = ARENA_ASSET_SCHEMA;
    d.level = 1.0f + (float)(slot % 10u);
    d.initial_tags.count = 1;
    d.initial_tags.ids[0] = ages_tag_id(slot % 2u ? "Team.Blue" : "Team.Red");
    ages_result r = api->actors_create(ctx, a->world, &d, 1, &a->actors[slot]);
    if (r < 0) return r;
    ages_ab_effect_spec s;
    memset(&s, 0, sizeof s);
    s.def = ARENA_FX_REGEN;
    s.source = a->actors[slot];
    s.target = a->actors[slot];
    s.level = 1.0f;
    ages_ab_apply_result applied;
    return api->effects_apply(ctx, a->world, &s, 1, &applied);
}

ages_result ages_ab_arena_setup(ages_ab_arena* a, const ages_ability_api* api, ages_plugin_ctx* ctx,
                                uint32_t actors)
{
    if (!actors || actors > ARENA_MAX_ACTORS) return AGES_ERR_INVALID_ARG;
    memset(a, 0, sizeof *a);
    a->lcg = 2026u;
    a->actor_count = actors;
    ages_ab_world_desc w;
    memset(&w, 0, sizeof w);
    w.size = sizeof w;
    w.version = AGES_AB_WORLD_DESC_VERSION;
    w.flags = AGES_AB_WORLD_EVENTS_ALL_ATTRIBUTES | AGES_AB_WORLD_EVENTS_ALL_TAGS;
    w.max_actors_hint = actors;
    w.seed = 7;
    ages_result r = api->world_create(ctx, &w, &a->world);
    for (uint32_t i = 0; r >= 0 && i < actors; ++i) r = spawn(a, api, ctx, i);
    return r;
}

ages_result ages_ab_arena_script(ages_ab_arena* a, const ages_ability_api* api, ages_plugin_ctx* ctx,
                                 ages_ab_arena_trace trace, void* user)
{
    static const uint64_t effects[] = {ARENA_FX_BURN,  ARENA_FX_BURN, ARENA_FX_BURN,    ARENA_FX_HASTE,
                                       ARENA_FX_STRIKE, ARENA_FX_NOVA, ARENA_FX_WARD,   ARENA_FX_FORTIFY,
                                       ARENA_FX_STORM,  ARENA_FX_STRIKE};
    const uint32_t f = a->frame++;
    ages_result r = AGES_OK;

    /* 12 applications a frame per 1000 actors. */
    uint32_t count = a->actor_count / 80u;
    if (count < 12u) count = 12u;
    if (count > ARENA_MAX_APPLY) count = ARENA_MAX_APPLY;
    ages_ab_effect_spec specs[ARENA_MAX_APPLY];
    ages_ab_apply_result results[ARENA_MAX_APPLY];
    memset(specs, 0, count * sizeof specs[0]);
    for (uint32_t i = 0; i < count; ++i) {
        ages_ab_effect_spec* s = &specs[i];
        s->def = effects[roll(a, (uint32_t)(sizeof effects / sizeof effects[0]))];
        /* Half the traffic goes to a small group, so that stacks fill up. */
        s->target = a->actors[roll(a, i < 6 ? (a->actor_count < 16 ? a->actor_count : 16) : a->actor_count)];
        s->source = a->actors[roll(a, i < 6 ? (a->actor_count < 4 ? a->actor_count : 4) : a->actor_count)];
        s->level = 1.0f + (float)roll(a, 5);
    }
    r = api->effects_apply(ctx, a->world, specs, count, results);
    if (r < 0) return r;
    for (uint32_t i = 0; i < count; ++i) {
        trace(user, &results[i].result, sizeof results[i].result);
        trace(user, &results[i].effect.id, sizeof results[i].effect.id);
        if (results[i].effect.id) a->recent[a->recent_next++ % ARENA_RECENT] = results[i].effect;
    }

    if (f % 17 == 16) { /* dispel something; it may have expired already */
        ages_ab_effect_remove rm;
        memset(&rm, 0, sizeof rm);
        rm.effect = a->recent[roll(a, ARENA_RECENT)];
        rm.stacks = roll(a, 2) ? 1 : -1;
        const ages_result gone = api->effects_remove(ctx, a->world, &rm, 1);
        trace(user, &gone, sizeof gone);
    }
    if (f % 23 == 22) { /* someone catches fire by other means, someone is put out */
        ages_ab_tag_delta d[2];
        d[0].actor = a->actors[roll(a, a->actor_count)];
        d[0].tag = ages_tag_id("Status.Burning");
        d[0].delta = 1;
        d[1].actor = a->actors[roll(a, a->actor_count)];
        d[1].tag = ages_tag_id("Status.Burning");
        d[1].delta = -1;
        r = api->tags_add_loose(ctx, a->world, d, 2);
        if (r < 0) return r;
    }
    if (f % 31 == 30) { /* one leaves, another arrives */
        const uint32_t slot = roll(a, a->actor_count);
        r = api->actors_destroy(ctx, a->world, &a->actors[slot], 1);
        if (r >= 0) r = spawn(a, api, ctx, slot);
        if (r < 0) return r;
        trace(user, &a->actors[slot].id, sizeof a->actors[slot].id);
    }
    if (f % 11 == 10) { /* healers */
        ages_ab_attr_write w[4];
        for (uint32_t i = 0; i < 4; ++i) {
            w[i].actor = a->actors[roll(a, i < 2 && a->actor_count > 16 ? 16 : a->actor_count)];
            w[i].attribute = ages_name_id("Health");
            w[i].value = 100.0f;
        }
        r = api->attributes_set_base(ctx, a->world, w, 4);
        if (r < 0) return r;
    }
    if (f % 7 == 6) {
        static const char* const names[] = {"Health", "MaxHealth", "Shield", "Armor", "MoveSpeed", "Mana"};
        ages_ab_attr_ref refs[6];
        float values[6];
        const ages_ab_actor who = a->actors[roll(a, a->actor_count < 16 ? a->actor_count : 16)];
        for (uint32_t i = 0; i < 6; ++i) {
            refs[i].actor = who;
            refs[i].attribute = ages_name_id(names[i]);
            refs[i]._pad0 = 0;
        }
        r = api->attributes_read(ctx, a->world, refs, 6, values, NULL);
        if (r < 0) return r;
        trace(user, values, sizeof values);
    }
    return AGES_OK;
}

ages_result ages_ab_arena_events(ages_ab_arena* a, const ages_ability_api* api, ages_plugin_ctx* ctx,
                                 ages_ab_arena_trace trace, void* user)
{
    const ages_ab_event* e = NULL;
    uint64_t n = 0;
    ages_result r = api->events_get(ctx, a->world, &e, &n);
    if (r < 0) return r;
    if (n) trace(user, e, n * sizeof *e);
    return api->events_consume(ctx, a->world, n);
}
