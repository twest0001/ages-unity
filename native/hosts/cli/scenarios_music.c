/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* The music system as a host drives it: a looping two-bar song with sections,
 * a step pattern, and commands over time (quantized jumps, mutes, transpose,
 * tempo, pause). Events and audio of every frame go into the trace, so a hot
 * swap must not change a single one. */
#include <string.h>

#include "ages/ages_music.h"
#include "scenarios.h"

#define MUS_FRAMES 800u /* one 60 Hz frame at 48 kHz */
#define MUS_EVENTS 128u

typedef struct music_host {
    ages_mus_player player;
} music_host;

/* Format 0, 960 ticks per quarter, 140 bpm: markers "A" and "B" on bars 1 and 2
 * (a track named SECTION is not needed: markers on the only track are read),
 * eight quarter notes. */
static uint32_t music_midi(uint8_t* out)
{
    static const uint8_t head[] = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0x03, 0xC0, 'M', 'T', 'r', 'k',
                                   0,   0,   0,   0};
    static const uint8_t tempo[] = {0x00, 0xFF, 0x51, 0x03, 0x06, 0x8A, 0x1B};
    static const uint8_t end[] = {0x00, 0xFF, 0x2F, 0x00};
    uint32_t n = sizeof head;
    memcpy(out, head, sizeof head);
    memcpy(out + n, tempo, sizeof tempo);
    n += sizeof tempo;
    for (int i = 0; i < 8; ++i) {
        const uint8_t pair[] = {0x00, 0x90, (uint8_t)(60 + i), 100, 0x87, 0x40, 0x80, (uint8_t)(60 + i), 0};
        memcpy(out + n, pair, sizeof pair);
        n += sizeof pair;
    }
    memcpy(out + n, end, sizeof end);
    n += sizeof end;
    out[sizeof head - 1] = (uint8_t)(n - sizeof head);
    return n;
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    (void)env;
    (void)state;
    const ages_mus_api* api = (const ages_mus_api*)target->api;
    uint8_t midi[256];
    ages_mus_song_desc song;
    memset(&song, 0, sizeof song);
    song.size = sizeof song;
    song.version = AGES_MUS_SONG_DESC_VERSION;
    song.midi = midi;
    song.midi_bytes = music_midi(midi);
    song.flags = AGES_MUS_SONG_LOOP;
    ages_result r = api->song_register(target->ctx, 1, &song);
    if (r < 0) return r;

    ages_mus_pattern_row rows[2];
    memset(rows, 0, sizeof rows);
    rows[0].note = 36;
    rows[0].velocity = 100;
    rows[0].on_mask = 0x1111;
    rows[1].note = 42;
    rows[1].velocity = 80;
    rows[1].on_mask = 0x5555;
    ages_mus_pattern_desc pattern;
    memset(&pattern, 0, sizeof pattern);
    pattern.size = sizeof pattern;
    pattern.version = AGES_MUS_PATTERN_DESC_VERSION;
    pattern.rows = rows;
    pattern.row_count = 2;
    pattern.page_count = 1;
    pattern.steps_per_page = 16;
    pattern.step_unit = AGES_MUS_QUANT_16TH;
    pattern.flags = AGES_MUS_PATTERN_LOOP;
    return api->pattern_register(target->ctx, 5, &pattern);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    music_host* s = (music_host*)state;
    const ages_mus_api* api = (const ages_mus_api*)env->system.api;
    ages_mus_player_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_MUS_PLAYER_DESC_VERSION;
    d.song_id = 1;
    d.sample_rate = 48000;
    d.flags = AGES_MUS_PLAYER_AUTOPLAY;
    ages_result r = api->player_create(env->system.ctx, &d, &s->player);
    if (r < 0) return r;
    ages_mus_command c;
    memset(&c, 0, sizeof c);
    c.player = s->player;
    c.kind = AGES_MUS_CMD_SET_PATTERN;
    c.bits = 5;
    return api->player_post(env->system.ctx, &c, 1);
}

static ages_result frame(ages_cli_env* env, void* state)
{
    music_host* s = (music_host*)state;
    const ages_mus_api* api = (const ages_mus_api*)env->system.api;
    ages_mus_command c;
    memset(&c, 0, sizeof c);
    c.player = s->player;
    c.tag = env->frame + 1u;
    const uint32_t phase = env->frame % 240u;
    int post = 1;
    if (phase == 30u) {
        c.kind = AGES_MUS_CMD_TRANSPOSE;
        c.quantize = AGES_MUS_QUANT_BAR;
        c.index = AGES_MUS_NONE;
        c.value = (float)((env->frame / 240u) % 5u);
    } else if (phase == 60u) {
        c.kind = AGES_MUS_CMD_SET_SPEED;
        c.quantize = AGES_MUS_QUANT_BEAT;
        c.value = (env->frame / 240u) % 2u ? 1.0f : 1.25f;
    } else if (phase == 120u) {
        c.kind = AGES_MUS_CMD_SEEK;
        c.quantize = AGES_MUS_QUANT_BEAT;
        c.index = AGES_MUS_UNIT_BAR_BEAT;
        c.bits = 2;
        c.value = 1.0f;
    } else if (phase == 150u) {
        c.kind = AGES_MUS_CMD_PAUSE;
        c.quantize = AGES_MUS_QUANT_8TH;
    } else if (phase == 170u) {
        c.kind = AGES_MUS_CMD_CONTINUE;
    } else {
        post = 0;
    }
    if (post) {
        const ages_result r = api->player_post(env->system.ctx, &c, 1);
        if (r < 0) return r;
    }

    float out[2 * MUS_FRAMES];
    ages_mus_event events[MUS_EVENTS];
    ages_mus_render_item item;
    memset(&item, 0, sizeof item);
    item.player = s->player;
    item.out = out;
    item.out_channels = 2;
    ages_mus_render_packet packet;
    memset(&packet, 0, sizeof packet);
    packet.size = sizeof packet;
    packet.version = AGES_MUS_RENDER_PACKET_VERSION;
    packet.items = &item;
    packet.events = events;
    packet.item_count = 1;
    packet.frames = MUS_FRAMES;
    packet.events_per_item = MUS_EVENTS;
    const ages_result r = api->render_range(env->system.ctx, &packet, 0, 1);
    if (r < 0) return r;
    if (item.status < 0 || item.event_count > MUS_EVENTS) return AGES_ERR_INTERNAL;
    ages_cli_trace(env, events, (uint64_t)item.event_count * sizeof events[0]);
    ages_cli_trace(env, out, sizeof out);
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_music = {
    "music", 0, sizeof(music_host), assets, setup, frame, 0,
};
