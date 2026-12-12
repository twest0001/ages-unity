/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Cinematics as a host drives them: a looping nested sequence played by four
 * players at different rates and loop modes, with pauses, jumps and stops.
 * Every record and every evaluated value is folded into the trace.
 *
 * `ages_host_cli swaptest cine <libA> <libB> --frames 2000 --every 50` must
 * match the run without swaps. */
#include <stdlib.h>
#include <string.h>

#include "ages/ages_cine.h"
#include "scenarios.h"

#define CINE_INNER 1u
#define CINE_OUTER 2u
#define CINE_PLAYERS 4
#define CINE_RECORDS 512
#define CINE_VALUES 64
#define CINE_SAMPLES 64
#define CINE_SLOTS 32

#define TRY(call)                    \
    do {                             \
        const ages_result r_ = call; \
        if (r_ < 0) return r_;       \
    } while (0)

typedef struct cine_host {
    ages_cine_player players[CINE_PLAYERS];
} cine_host;

static ages_cview view(const void* data, uint64_t count, uint32_t stride)
{
    ages_cview v;
    memset(&v, 0, sizeof(v));
    v.data = count ? data : NULL;
    v.count = count;
    v.stride = stride;
    return v;
}
#define VIEW(array) view(array, sizeof(array) / sizeof((array)[0]), (uint32_t)sizeof((array)[0]))

static ages_cine_key curve_key(int32_t tick, double value, uint32_t flags)
{
    ages_cine_key k;
    memset(&k, 0, sizeof(k));
    k.tick = tick;
    k.flags = flags;
    k.value = value;
    return k;
}

static ages_cine_channel_desc channel(int32_t kind, uint32_t first, uint32_t count)
{
    ages_cine_channel_desc c;
    memset(&c, 0, sizeof(c));
    c.kind = kind;
    c.first_key = first;
    c.key_count = count;
    return c;
}

static ages_cine_section_desc make_section(int32_t start, int32_t end, uint32_t first_channel, uint32_t channels)
{
    ages_cine_section_desc s;
    memset(&s, 0, sizeof(s));
    s.start_tick = start;
    s.end_tick = end;
    s.first_channel = first_channel;
    s.channel_count = channels;
    s.weight_channel = -1;
    s.payload = -1;
    return s;
}

static ages_cine_track_desc make_track(int32_t type, int32_t binding, const char* property, uint32_t first_section,
                                       uint32_t sections)
{
    ages_cine_track_desc t;
    memset(&t, 0, sizeof(t));
    t.type = type;
    t.binding = binding;
    t.property_id = property ? ages_name_id(property) : 0u;
    t.first_section = first_section;
    t.section_count = sections;
    return t;
}

static ages_cine_sequence_desc empty_desc(int32_t end)
{
    ages_cine_sequence_desc d;
    memset(&d, 0, sizeof(d));
    d.size = sizeof(d);
    d.version = 1u;
    d.tick_rate.num = 2400;
    d.tick_rate.den = 1;
    d.display_rate.num = 30;
    d.display_rate.den = 1;
    d.end_tick = end;
    return d;
}

/* Cook, register under `id`, and return the content hash. */
static ages_result load(const ages_loader_binding* target, ages_asset_id id, const ages_cine_sequence_desc* desc,
                        uint64_t* out_hash)
{
    const ages_cine_api* api = (const ages_cine_api*)target->api;
    uint64_t size = 0;
    ages_result r = api->sequence_cook(target->ctx, desc, NULL, 0, &size);
    if (r != AGES_ERR_BUFFER_TOO_SMALL) return r < 0 ? r : AGES_ERR_STATE;
    void* blob = malloc((size_t)size);
    if (!blob) return AGES_ERR_OUT_OF_MEMORY;
    r = api->sequence_cook(target->ctx, desc, blob, size, &size);
    if (r == AGES_OK) {
        ages_asset_header header;
        memcpy(&header, blob, sizeof(header));
        if (out_hash) *out_hash = header.content_hash;
        r = api->asset_register(target->ctx, id, blob, size);
    }
    free(blob);
    return r;
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    (void)env;
    (void)state;
    const uint32_t cubic = AGES_CINE_INTERP_CUBIC | AGES_CINE_TANGENT_AUTO;

    /* Inner: a curve, an event track and an animation clip. */
    ages_cine_binding_desc binding;
    memset(&binding, 0, sizeof(binding));
    binding.name_id = ages_name_id("actor");
    binding.parent = -1;

    ages_cine_key keys[4];
    keys[0] = curve_key(0, 0.0, cubic);
    keys[1] = curve_key(1200, 5.0, cubic);
    keys[2] = curve_key(2400, 2.0, cubic);
    keys[3] = curve_key(4799, 8.0, cubic);
    const ages_cine_event_key events[2] = {{600, 11u, 1, 0.5f}, {4000, 12u, 2, 1.5f}};
    ages_cine_channel_desc channels[2];
    channels[0] = channel(AGES_CINE_CHANNEL_CURVE, 0, 4);
    channels[1] = channel(AGES_CINE_CHANNEL_EVENT, 0, 2);

    ages_cine_clip_desc clip;
    memset(&clip, 0, sizeof(clip));
    clip.clip_id = 7u;
    clip.flags = AGES_CINE_CLIP_LOOP;
    clip.play_rate = 1.25f;
    clip.duration_seconds = 0.7f;

    ages_cine_section_desc sections[3];
    sections[0] = make_section(0, 4800, 0, 1);
    sections[1] = make_section(0, 4800, 1, 1);
    sections[2] = make_section(300, 4500, 0, 0);
    sections[2].payload = 0;
    sections[2].ease_in_ticks = 600;
    sections[2].ease_out_ticks = 600;
    sections[2].ease_in_curve = AGES_CINE_EASE_SIN + AGES_CINE_EASE_INOUT;
    sections[2].ease_out_curve = AGES_CINE_EASE_CUBIC + AGES_CINE_EASE_OUT;

    ages_cine_track_desc tracks[3];
    tracks[0] = make_track(AGES_CINE_TRACK_FLOAT, 0, "glow", 0, 1);
    tracks[1] = make_track(AGES_CINE_TRACK_EVENT, -1, NULL, 1, 1);
    tracks[2] = make_track(AGES_CINE_TRACK_ANIMATION, 0, NULL, 2, 1);

    ages_cine_sequence_desc inner = empty_desc(4800);
    inner.bindings = view(&binding, 1, (uint32_t)sizeof(binding));
    inner.tracks = VIEW(tracks);
    inner.sections = VIEW(sections);
    inner.channels = VIEW(channels);
    inner.keys = VIEW(keys);
    inner.event_keys = VIEW(events);
    inner.clips = view(&clip, 1, (uint32_t)sizeof(clip));
    uint64_t inner_hash = 0;
    TRY(load(target, CINE_INNER, &inner, &inner_hash));

    /* Outer: a spawnable door, a restored ramp and the inner sequence twice as
     * long as itself, looping. */
    ages_cine_binding_desc door;
    memset(&door, 0, sizeof(door));
    door.name_id = ages_name_id("door");
    door.flags = AGES_CINE_BINDING_SPAWNABLE;
    door.parent = -1;

    ages_cine_key ramp[2];
    ramp[0] = curve_key(0, 0.0, AGES_CINE_INTERP_LINEAR);
    ramp[1] = curve_key(9599, 10.0, AGES_CINE_INTERP_LINEAR);
    const ages_cine_channel_desc ramp_channel = channel(AGES_CINE_CHANNEL_CURVE, 0, 2);

    ages_cine_sub_desc sub;
    memset(&sub, 0, sizeof(sub));
    sub.content_hash = inner_hash;
    sub.play_rate = 1.5f;
    sub.flags = AGES_CINE_SUB_LOOP;
    sub.start_offset_ticks = 100;
    sub.first_loop_offset_ticks = 200;

    ages_cine_section_desc outer_sections[3];
    outer_sections[0] = make_section(1000, 7000, 0, 0);
    outer_sections[1] = make_section(500, 8000, 0, 1);
    outer_sections[1].completion = AGES_CINE_COMPLETION_RESTORE;
    outer_sections[2] = make_section(0, 9600, 0, 0);
    outer_sections[2].payload = 0;

    ages_cine_track_desc outer_tracks[3];
    outer_tracks[0] = make_track(AGES_CINE_TRACK_ACTIVATION, 0, NULL, 0, 1);
    outer_tracks[1] = make_track(AGES_CINE_TRACK_FLOAT, 0, "open", 1, 1);
    outer_tracks[2] = make_track(AGES_CINE_TRACK_SEQUENCE, -1, NULL, 2, 1);

    ages_cine_sequence_desc outer = empty_desc(9600);
    outer.bindings = view(&door, 1, (uint32_t)sizeof(door));
    outer.tracks = VIEW(outer_tracks);
    outer.sections = VIEW(outer_sections);
    outer.channels = view(&ramp_channel, 1, (uint32_t)sizeof(ramp_channel));
    outer.keys = VIEW(ramp);
    outer.subs = view(&sub, 1, (uint32_t)sizeof(sub));
    return load(target, CINE_OUTER, &outer, NULL);
}

static ages_result play(ages_cli_env* env, ages_cine_player player, float rate, int32_t loop_mode)
{
    const ages_cine_api* api = (const ages_cine_api*)env->system.api;
    ages_cine_play_params params;
    memset(&params, 0, sizeof(params));
    params.size = sizeof(params);
    params.version = 1u;
    params.rate = rate;
    params.loop_mode = loop_mode;
    params.loop_count = -1;
    return api->player_play(env->system.ctx, player, &params);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    cine_host* h = (cine_host*)state;
    const ages_cine_api* api = (const ages_cine_api*)env->system.api;
    for (int i = 0; i < CINE_PLAYERS; ++i) {
        ages_cine_player_desc d;
        memset(&d, 0, sizeof(d));
        d.size = sizeof(d);
        d.version = 1u;
        d.asset = i == 3 ? CINE_INNER : CINE_OUTER;
        d.finish = i == 1 ? AGES_CINE_FINISH_HOLD : AGES_CINE_FINISH_RESTORE;
        TRY(api->player_create(env->system.ctx, &d, &h->players[i]));
    }
    TRY(play(env, h->players[0], 1.0f, AGES_CINE_LOOP_REPEAT));
    TRY(play(env, h->players[1], 0.7f, AGES_CINE_LOOP_NONE));
    TRY(play(env, h->players[2], -1.3f, AGES_CINE_LOOP_PINGPONG));
    return play(env, h->players[3], 2.0f, AGES_CINE_LOOP_PINGPONG);
}

static ages_result frame(ages_cli_env* env, void* state)
{
    cine_host* h = (cine_host*)state;
    const ages_cine_api* api = (const ages_cine_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const uint32_t f = env->frame;

    if (f % 97u == 40u) TRY(api->player_pause(ctx, h->players[0]));
    if (f % 97u == 55u) TRY(play(env, h->players[0], 1.0f, AGES_CINE_LOOP_REPEAT));
    if (f % 150u == 70u) {
        ages_cine_time t;
        t.tick = (int32_t)((f * 37u) % 9600u);
        t.subframe = 0.25f;
        TRY(api->player_set_time(ctx, h->players[1], t, AGES_CINE_SET_JUMP));
    }
    if (f % 211u == 100u) TRY(api->player_stop(ctx, h->players[2]));
    if (f % 211u == 130u) TRY(play(env, h->players[2], -1.3f, AGES_CINE_LOOP_PINGPONG));
    if (f % 300u == 299u) TRY(play(env, h->players[1], 0.7f, AGES_CINE_LOOP_NONE));

    ages_cine_record records[CINE_RECORDS];
    uint32_t count = 0;
    TRY(api->advance(ctx, 1.0 / 30.0, records, CINE_RECORDS, &count));
    ages_cli_trace(env, records, (uint64_t)count * sizeof(records[0]));

    /* Answer every capture with a value that depends only on the slot. */
    for (uint32_t i = 0; i < count; ++i) {
        const ages_cine_record* r = &records[i];
        if (r->type != AGES_CINE_RECORD_CAPTURE) continue;
        ages_cine_player_info info;
        info.size = sizeof(info);
        info.version = 1u;
        TRY(api->player_info(ctx, r->player, &info));
        ages_cine_slot_desc slots[CINE_SLOTS];
        uint32_t slot_count = 0;
        TRY(api->asset_slots(ctx, info.asset, slots, CINE_SLOTS, &slot_count));
        if (r->slot < 0 || (uint32_t)r->slot >= slot_count) return AGES_ERR_STATE;
        const uint32_t components = slots[r->slot].component_count;
        double values[AGES_CINE_MAX_COMPONENTS];
        if (!components || components > AGES_CINE_MAX_COMPONENTS) continue;
        for (uint32_t c = 0; c < components; ++c) values[c] = 0.5 + (double)r->slot;
        TRY(api->player_set_initial(ctx, r->player, (uint32_t)r->slot, values, components));
    }

    for (int i = 0; i < CINE_PLAYERS; ++i) {
        double values[CINE_VALUES];
        ages_cine_sample samples[CINE_SAMPLES];
        uint32_t sample_counts[CINE_SLOTS], slot_flags[CINE_SLOTS];
        memset(values, 0, sizeof(values));
        memset(samples, 0, sizeof(samples));
        memset(sample_counts, 0, sizeof(sample_counts));
        memset(slot_flags, 0, sizeof(slot_flags));
        const uint32_t base = 0;
        ages_cine_eval_batch batch;
        memset(&batch, 0, sizeof(batch));
        batch.size = sizeof(batch);
        batch.version = 1u;
        batch.players = &h->players[i];
        batch.value_base = &base;
        batch.sample_base = &base;
        batch.slot_base = &base;
        batch.values = values;
        batch.samples = samples;
        batch.sample_counts = sample_counts;
        batch.slot_flags = slot_flags;
        batch.count = 1;
        batch.value_capacity = CINE_VALUES;
        batch.sample_capacity = CINE_SAMPLES;
        batch.slot_capacity = CINE_SLOTS;
        TRY(api->evaluate(ctx, &batch, 0, 1));
        ages_cli_trace(env, values, sizeof(values));
        ages_cli_trace(env, samples, sizeof(samples));
        ages_cli_trace(env, sample_counts, sizeof(sample_counts));
        ages_cli_trace(env, slot_flags, sizeof(slot_flags));
    }
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_cine = {"cine", NULL, sizeof(cine_host), assets, setup, frame, NULL};
