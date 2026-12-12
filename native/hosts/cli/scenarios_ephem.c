/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Two-second game days stepped at 60 Hz, starting before midnight: a keyframed
 * channel, a sine channel, a volume modifier the observer walks in and out of,
 * and a time modifier that holds the time for a while. The trace is what a host
 * would apply to its scene, so swaptest compares a run with hot-swaps against an
 * uninterrupted one. */
#include <string.h>

#include "ages/ages_ephem.h"
#include "scenarios.h"

#define EPHEM_TRY(expr)                 \
    do {                                \
        const ages_result r_ = (expr);  \
        if (r_ < 0) return r_;          \
    } while (0)

#define VOLUME_MODIFIER 1u
#define HOLD_MODIFIER   2u

typedef struct ephem_host {
    ages_ephem ephem;
    uint32_t fog;
    uint32_t glow;
} ephem_host;

static ages_result setup(ages_cli_env* env, void* state)
{
    ephem_host* h = (ephem_host*)state;
    const ages_ephem_api* api = (const ages_ephem_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;

    EPHEM_TRY(api->create(ctx, 0, &h->ephem));
    h->fog = ages_name_id("fog");
    h->glow = ages_name_id("glow");

    ages_ephem_observer observer;
    observer.size = sizeof(observer);
    observer.version = 1;
    EPHEM_TRY(api->default_observer(ctx, &observer));
    observer.latitude_rad = 0.785398163397448; /* 45 north */
    EPHEM_TRY(api->set_observer(ctx, h->ephem, &observer));

    ages_ephem_date date;
    memset(&date, 0, sizeof(date));
    date.year = 2026;
    date.month = 3;
    date.day = 28;
    EPHEM_TRY(api->set_date(ctx, h->ephem, &date));

    ages_ephem_clock clock;
    clock.size = sizeof(clock);
    clock.version = 1;
    EPHEM_TRY(api->default_clock(ctx, &clock));
    clock.time_per_cycle_s = 2.0;
    clock.initial_time_hours = 22.0;
    clock.time_hours = 22.0;
    clock.flags = AGES_EPHEM_CLOCK_RUN | AGES_EPHEM_CLOCK_ADVANCE_DATE;
    EPHEM_TRY(api->set_clock(ctx, h->ephem, &clock));

    static const ages_ephem_key keys[3] = {{0.0f, 0.2f, 0.0f, 0.0f}, {12.0f, 1.0f, 0.0f, 0.0f},
                                           {24.0f, 0.2f, 0.0f, 0.0f}};
    ages_ephem_channel_desc channel;
    memset(&channel, 0, sizeof(channel));
    channel.size = sizeof(channel);
    channel.version = 1;
    channel.id = h->fog;
    channel.kind = AGES_EPHEM_CHANNEL_KEYS;
    channel.interp = AGES_EPHEM_INTERP_HERMITE;
    channel.keys.data = keys;
    channel.keys.count = 3;
    channel.keys.stride = sizeof(ages_ephem_key);
    EPHEM_TRY(api->channel_set(ctx, h->ephem, &channel));

    memset(&channel, 0, sizeof(channel));
    channel.size = sizeof(channel);
    channel.version = 1;
    channel.id = h->glow;
    channel.kind = AGES_EPHEM_CHANNEL_SINE;
    channel.amplitude = 2.0f;
    channel.frequency = 1.0f;
    channel.vertical_shift = 1.0f;
    EPHEM_TRY(api->channel_set(ctx, h->ephem, &channel));

    const ages_ephem_override thick = {h->fog, 3.0f};
    ages_ephem_modifier_desc modifier;
    memset(&modifier, 0, sizeof(modifier));
    modifier.size = sizeof(modifier);
    modifier.version = 1;
    modifier.id = VOLUME_MODIFIER;
    modifier.mode = AGES_EPHEM_MODIFIER_VOLUME;
    modifier.blend_distance = 5.0f;
    modifier.overrides.data = &thick;
    modifier.overrides.count = 1;
    modifier.overrides.stride = sizeof(ages_ephem_override);
    EPHEM_TRY(api->modifier_set(ctx, h->ephem, &modifier));

    memset(&modifier, 0, sizeof(modifier));
    modifier.size = sizeof(modifier);
    modifier.version = 1;
    modifier.id = HOLD_MODIFIER;
    modifier.priority = 1;
    modifier.mode = AGES_EPHEM_MODIFIER_TIME;
    modifier.flags = AGES_EPHEM_MODIFIER_STATIC_TIME;
    modifier.blend_time_s = 0.5f;
    modifier.static_time_hours = 12.0f;
    EPHEM_TRY(api->modifier_set(ctx, h->ephem, &modifier));
    return AGES_OK;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    ephem_host* h = (ephem_host*)state;
    const ages_ephem_api* api = (const ages_ephem_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;

    /* Walk from 10 units outside the volume to 10 inside and back. */
    const uint32_t step = env->frame % 200u;
    const float walk = (float)(step < 100u ? step : 200u - step);
    ages_ephem_modifier_input inputs[2];
    memset(inputs, 0, sizeof(inputs));
    inputs[0].id = VOLUME_MODIFIER;
    inputs[0].enabled = 1;
    inputs[0].signed_distance = 10.0f - 0.2f * walk;
    inputs[1].id = HOLD_MODIFIER;
    inputs[1].enabled = (env->frame % 300u) >= 200u ? 1u : 0u;
    EPHEM_TRY(api->modifiers_update(ctx, h->ephem, inputs, 2));
    EPHEM_TRY(api->advance(ctx, h->ephem, 1.0 / 60.0));

    ages_ephem_frame f;
    f.size = sizeof(f);
    f.version = 1;
    EPHEM_TRY(api->evaluate(ctx, h->ephem, &f));
    ages_cli_trace(env, &f.julian_date_utc, sizeof(f.julian_date_utc));
    ages_cli_trace(env, &f.apparent_time_hours, sizeof(f.apparent_time_hours));
    ages_cli_trace(env, &f.sun.direction, sizeof(f.sun.direction));
    ages_cli_trace(env, &f.moon.direction, sizeof(f.moon.direction));
    ages_cli_trace(env, &f.moon_light_scale, sizeof(f.moon_light_scale));

    const uint32_t ids[2] = {h->fog, h->glow};
    float values[2];
    uint8_t found[2];
    EPHEM_TRY(api->sample_channels(ctx, h->ephem, ids, 2, values, found));
    if (!found[0] || !found[1]) return AGES_ERR_INTERNAL; /* channels survive a swap */
    ages_cli_trace(env, values, sizeof(values));
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_ephem = {
    "ephem", 0, sizeof(ephem_host), 0, setup, frame, 0,
};
