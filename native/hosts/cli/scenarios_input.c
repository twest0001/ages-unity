/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * Scripted keys driving two players: accumulation, a chord, hold, tap and pulse
 * triggers, a second context that comes and goes, and a remap that is set and
 * reset. The same frames always give the same events, so a swap must not change
 * the trace. */
#include <stdio.h>
#include <string.h>

#include "ages/ages_input.h"
#include "scenarios.h"

enum { KEY_W = 1, KEY_S, KEY_SHIFT, KEY_E, KEY_T, KEY_P, KEY_COUNT = KEY_P };
enum { ACT_MOVE = 10, ACT_SHIFT, ACT_SPRINT, ACT_CHARGE, ACT_TAP, ACT_PULSE, ACT_MENU };
enum { CTX_BASE = 100, CTX_MENU };
enum { PLAYERS = 2, PLAYER_LAG = 37, NAME_CHARGE = 500 };

typedef struct input_scene {
    ages_input_player players[PLAYERS];
    uint64_t events;
} input_scene;

static const ages_input_api* api_of(const ages_loader_binding* b) { return (const ages_input_api*)b->api; }

static ages_result action(const ages_loader_binding* b, uint32_t id, int32_t value_type, int32_t accumulation,
                          int32_t trigger_type, float p0)
{
    struct {
        ages_input_action_header header;
        ages_input_trigger_def trigger;
    } blob;
    uint64_t size = sizeof(blob.header);
    memset(&blob, 0, sizeof(blob));
    blob.header.magic = AGES_INPUT_ACTION_MAGIC;
    blob.header.version = AGES_INPUT_ASSET_VERSION;
    blob.header.value_type = value_type;
    blob.header.accumulation = accumulation;
    blob.header.flags = AGES_INPUT_ACTION_CONSUME_INPUT;
    if (trigger_type) {
        blob.header.trigger_count = 1;
        blob.trigger.type = trigger_type;
        blob.trigger.actuation = AGES_INPUT_DEFAULT_ACTUATION;
        blob.trigger.p0 = p0;
        size += sizeof(blob.trigger);
    }
    blob.header.total_size = (uint32_t)size;
    return api_of(b)->action_register(b->ctx, id, &blob, size);
}

typedef struct bind {
    uint32_t action, key;
    int negate;
    uint32_t chord; /* chording action, or 0 */
} bind;

static ages_result context(const ages_loader_binding* b, uint32_t id, const bind* binds, uint32_t count)
{
    enum { MAX_BINDS = 8 };
    /* Every field is 4 bytes wide, so the parts are contiguous. */
    unsigned char blob[sizeof(ages_input_context_header) + sizeof(ages_input_profile_def) +
                       MAX_BINDS * (sizeof(ages_input_mapping_def) + sizeof(ages_input_modifier_def) +
                                    sizeof(ages_input_trigger_def))];
    ages_input_context_header header;
    ages_input_profile_def profile;
    ages_input_mapping_def mappings[MAX_BINDS];
    ages_input_modifier_def modifiers[MAX_BINDS];
    ages_input_trigger_def triggers[MAX_BINDS];
    uint32_t mods = 0, trigs = 0, i;
    size_t at;

    if (count > MAX_BINDS) return AGES_ERR_INVALID_ARG;
    memset(&header, 0, sizeof(header));
    memset(&profile, 0, sizeof(profile));
    memset(mappings, 0, sizeof(mappings));
    memset(modifiers, 0, sizeof(modifiers));
    memset(triggers, 0, sizeof(triggers));
    for (i = 0; i < count; ++i) {
        mappings[i].action_id = binds[i].action;
        mappings[i].key_id = binds[i].key;
        if (binds[i].action == ACT_CHARGE) mappings[i].name_id = NAME_CHARGE;
        mappings[i].first_modifier = mods;
        mappings[i].first_trigger = trigs;
        if (binds[i].negate) {
            modifiers[mods].type = AGES_INPUT_MOD_NEGATE;
            modifiers[mods].flags = AGES_INPUT_NEGATE_X;
            mappings[i].modifier_count = 1;
            ++mods;
        }
        if (binds[i].chord) {
            triggers[trigs].type = AGES_INPUT_TRIG_CHORD;
            triggers[trigs].actuation = AGES_INPUT_DEFAULT_ACTUATION;
            triggers[trigs].action_id = binds[i].chord;
            mappings[i].trigger_count = 1;
            ++trigs;
        }
    }
    header.magic = AGES_INPUT_CONTEXT_MAGIC;
    header.version = AGES_INPUT_ASSET_VERSION;
    header.profile_count = 1;
    header.mapping_count = count;
    header.modifier_count = mods;
    header.trigger_count = trigs;
    profile.mapping_count = count;

    at = sizeof(header);
    memcpy(blob + at, &profile, sizeof(profile));
    at += sizeof(profile);
    memcpy(blob + at, mappings, count * sizeof(mappings[0]));
    at += count * sizeof(mappings[0]);
    memcpy(blob + at, modifiers, mods * sizeof(modifiers[0]));
    at += mods * sizeof(modifiers[0]);
    memcpy(blob + at, triggers, trigs * sizeof(triggers[0]));
    at += trigs * sizeof(triggers[0]);
    header.total_size = (uint32_t)at;
    memcpy(blob, &header, sizeof(header));
    return api_of(b)->context_register(b->ctx, id, blob, at);
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    static const bind base[] = {
        {ACT_SHIFT, KEY_SHIFT, 0, 0}, {ACT_MOVE, KEY_W, 0, 0},   {ACT_MOVE, KEY_S, 1, 0},
        {ACT_SPRINT, KEY_W, 0, ACT_SHIFT}, {ACT_CHARGE, KEY_E, 0, 0}, {ACT_TAP, KEY_T, 0, 0},
        {ACT_PULSE, KEY_P, 0, 0},
    };
    static const bind menu[] = {{ACT_MENU, KEY_W, 0, 0}, {ACT_MENU, KEY_E, 0, 0}};
    ages_input_key_desc keys[KEY_COUNT];
    ages_result r;
    uint32_t i;
    (void)env;
    (void)state;
    memset(keys, 0, sizeof(keys));
    for (i = 0; i < KEY_COUNT; ++i) {
        keys[i].id = i + 1;
        keys[i].value_type = AGES_INPUT_VALUE_BOOL;
    }
    r = api_of(target)->keys_register(target->ctx, keys, KEY_COUNT);
    if (r >= 0) r = action(target, ACT_MOVE, AGES_INPUT_VALUE_AXIS1, AGES_INPUT_ACCUMULATE_SUM, 0, 0.f);
    if (r >= 0) r = action(target, ACT_SHIFT, AGES_INPUT_VALUE_BOOL, 0, 0, 0.f);
    if (r >= 0) r = action(target, ACT_SPRINT, AGES_INPUT_VALUE_BOOL, 0, 0, 0.f);
    if (r >= 0) r = action(target, ACT_CHARGE, AGES_INPUT_VALUE_BOOL, 0, AGES_INPUT_TRIG_HOLD, 0.5f);
    if (r >= 0) r = action(target, ACT_TAP, AGES_INPUT_VALUE_BOOL, 0, AGES_INPUT_TRIG_TAP, 0.2f);
    if (r >= 0) r = action(target, ACT_PULSE, AGES_INPUT_VALUE_BOOL, 0, AGES_INPUT_TRIG_PULSE, 0.25f);
    if (r >= 0) r = action(target, ACT_MENU, AGES_INPUT_VALUE_BOOL, 0, 0, 0.f);
    if (r >= 0) r = context(target, CTX_BASE, base, (uint32_t)(sizeof(base) / sizeof(base[0])));
    if (r >= 0) r = context(target, CTX_MENU, menu, (uint32_t)(sizeof(menu) / sizeof(menu[0])));
    return r;
}

static ages_result setup(ages_cli_env* env, void* state)
{
    input_scene* s = (input_scene*)state;
    const ages_input_api* api = api_of(&env->system);
    ages_result r = AGES_OK;
    uint32_t i;
    for (i = 0; i < PLAYERS && r >= 0; ++i) {
        r = api->player_create(env->system.ctx, &s->players[i]);
        if (r >= 0) r = api->player_add_context(env->system.ctx, s->players[i], CTX_BASE, 0, 0);
    }
    return r;
}

/* Each key is held for part of a cycle of its own length. */
static int key_down(uint32_t key, uint32_t frame)
{
    static const uint32_t period[KEY_COUNT + 1] = {1, 90, 140, 200, 110, 47, 160};
    static const uint32_t held[KEY_COUNT + 1] = {0, 50, 30, 90, 55, 6, 100};
    return frame % period[key] < held[key];
}

/* One player's context changes, remap and key edges for this frame. The second
 * player runs the same script later. */
static ages_result drive(ages_cli_env* env, ages_input_player player, uint32_t at)
{
    const ages_input_api* api = api_of(&env->system);
    ages_input_key_event keys[KEY_COUNT];
    uint32_t n = 0, k;
    ages_result r = AGES_OK;

    if (at % 600 == 300) r = api->player_add_context(env->system.ctx, player, CTX_MENU, 10, 0);
    if (r >= 0 && at % 600 == 480) r = api->player_remove_context(env->system.ctx, player, CTX_MENU, 0);
    if (r >= 0 && at % 900 == 200) {
        const ages_input_remap remap = {0, NAME_CHARGE, 0, 0, KEY_T};
        r = api->remap_set(env->system.ctx, player, &remap);
    }
    if (r >= 0 && at % 900 == 650) r = api->remap_reset(env->system.ctx, player, 0, AGES_INPUT_NONE);
    if (r < 0) return r;

    memset(keys, 0, sizeof(keys));
    for (k = 1; k <= KEY_COUNT; ++k) {
        const int now = key_down(k, at);
        const int before = at ? key_down(k, at - 1) : 0;
        if (now == before) continue;
        keys[n].key_id = k;
        keys[n].kind = now ? AGES_INPUT_EVENT_PRESS : AGES_INPUT_EVENT_RELEASE;
        ++n;
    }
    return api->player_submit(env->system.ctx, player, keys, n);
}

static ages_result frame(ages_cli_env* env, void* state)
{
    input_scene* s = (input_scene*)state;
    const ages_input_api* api = api_of(&env->system);
    ages_input_event events[64];
    uint32_t count = 0, i;
    ages_result r = AGES_OK;

    for (i = 0; i < PLAYERS && r >= 0; ++i)
        if (env->frame >= i * PLAYER_LAG) r = drive(env, s->players[i], env->frame - i * PLAYER_LAG);
    if (r >= 0) r = api->update(env->system.ctx, 1.0f / 60.0f);
    if (r >= 0) r = api->events(env->system.ctx, events, 64, &count);
    if (r < 0) return r;
    s->events += count;
    ages_cli_trace(env, events, (uint64_t)count * sizeof(events[0]));
    return AGES_OK;
}

static void teardown(ages_cli_env* env, void* state)
{
    (void)env;
    printf("input: %llu action events\n", (unsigned long long)((const input_scene*)state)->events);
}

const ages_cli_scenario ages_cli_scenario_input = {
    "input", 0, sizeof(input_scene), assets, setup, frame, teardown,
};
