// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Players through the public table: MIDI notes and beats, quantized commands,
// split rendering, lookahead, a step pattern and the state blob. No sound is
// asserted (test_sampler covers the synth).
#include <stdint.h>
#include <string.h>
#include <vector>

#include "ages/ages_music.h"
#include "tests/test_support.hpp"

AGES_EXTERN_C const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace {

constexpr uint32_t kRate = 48000;
constexpr uint32_t kQuarter = kRate / 2;  // frames at 120 bpm

// Format 0, 960 ticks per quarter, no tempo: middle C for one quarter on beats 1 and 2.
std::vector<uint8_t> two_notes()
{
    const uint8_t track[] = {
        0x00, 0x90, 60, 100, 0x87, 0x40, 0x80, 60, 0,  // delta 960
        0x00, 0x90, 62, 90,  0x87, 0x40, 0x80, 62, 0,
        0x00, 0xFF, 0x2F, 0x00,
    };
    std::vector<uint8_t> out = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0x03, 0xC0,
                                'M', 'T', 'r', 'k', 0, 0, 0, (uint8_t)sizeof track};
    out.insert(out.end(), track, track + sizeof track);
    return out;
}

struct Rig {
    TestHost test;
    const ages_plugin_desc* desc = nullptr;
    const ages_mus_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    ages_mus_player player = {};
    std::vector<ages_mus_event> seen;  // frames made absolute
    uint64_t frames = 0;
};

void open_rig(Rig& r)
{
    r.desc = ages_plugin_get(AGES_ABI_MAJOR);
    r.api = static_cast<const ages_mus_api*>(r.desc->api);
    CHECK(r.desc->init(&r.test.api, &r.ctx) == AGES_OK);
    const std::vector<uint8_t> midi = two_notes();
    ages_mus_song_desc song = {};
    song.size = sizeof song;
    song.version = AGES_MUS_SONG_DESC_VERSION;
    song.midi = midi.data();
    song.midi_bytes = midi.size();
    CHECK(r.api->song_register(r.ctx, 1, &song) == AGES_OK);
}

void make_player(Rig& r, uint32_t flags)
{
    ages_mus_player_desc d = {};
    d.size = sizeof d;
    d.version = AGES_MUS_PLAYER_DESC_VERSION;
    d.song_id = 1;
    d.sample_rate = kRate;
    d.flags = flags;
    CHECK(r.api->player_create(r.ctx, &d, &r.player) == AGES_OK);
}

void render(Rig& r, uint32_t frames, uint32_t step)
{
    std::vector<ages_mus_event> events(128);
    std::vector<float> out(2 * (size_t)step);
    while (frames) {
        const uint32_t n = frames < step ? frames : step;
        ages_mus_render_item item = {};
        item.player = r.player;
        item.out = out.data();
        item.out_channels = 2;
        ages_mus_render_packet packet = {};
        packet.size = sizeof packet;
        packet.version = AGES_MUS_RENDER_PACKET_VERSION;
        packet.items = &item;
        packet.events = events.data();
        packet.item_count = 1;
        packet.frames = n;
        packet.events_per_item = (uint32_t)events.size();
        CHECK(r.api->render_range(r.ctx, &packet, 0, 1) == AGES_OK);
        CHECK(item.status >= 0 && item.event_count <= events.size() && item.frames_written == n);
        for (uint32_t i = 0; i < item.event_count && i < events.size(); ++i) {
            ages_mus_event e = events[i];
            e.frame += (uint32_t)r.frames;
            r.seen.push_back(e);
        }
        r.frames += n;
        frames -= n;
    }
}

const ages_mus_event* find(const Rig& r, int32_t kind, uint32_t nth = 0)
{
    for (const ages_mus_event& e : r.seen)
        if (e.kind == kind && !nth--) return &e;
    return nullptr;
}

uint32_t count(const Rig& r, int32_t kind)
{
    uint32_t n = 0;
    for (const ages_mus_event& e : r.seen) n += e.kind == kind;
    return n;
}

bool same(const Rig& a, const Rig& b)
{
    return a.seen.size() == b.seen.size() &&
           (a.seen.empty() || !memcmp(a.seen.data(), b.seen.data(), a.seen.size() * sizeof a.seen[0]));
}

bool close_to(uint32_t frame, uint32_t wanted) { return frame + 256 > wanted && frame < wanted + 256; }

void close_rig(Rig& r)
{
    r.desc->shutdown(r.ctx);
    CHECK(r.test.live == 0);
}

void notes_and_split()
{
    Rig a, b;
    open_rig(a);
    open_rig(b);
    make_player(a, AGES_MUS_PLAYER_AUTOPLAY);
    make_player(b, AGES_MUS_PLAYER_AUTOPLAY);
    render(a, 3 * kQuarter, 3 * kQuarter / 128);
    render(b, 3 * kQuarter, 997);
    CHECK(count(a, AGES_MUS_EVENT_NOTE_ON) == 2 && count(a, AGES_MUS_EVENT_NOTE_OFF) == 2);
    const ages_mus_event* second = find(a, AGES_MUS_EVENT_NOTE_ON, 1);
    CHECK(second && second->bits == 62 && close_to(second->frame, kQuarter));
    CHECK(count(a, AGES_MUS_EVENT_BEAT) >= 3);
    CHECK(same(a, b));
    close_rig(a);
    close_rig(b);
}

void quantized_stop_and_holds()
{
    Rig r;
    open_rig(r);
    make_player(r, AGES_MUS_PLAYER_AUTOPLAY);
    CHECK(r.api->song_unregister(r.ctx, 1) == AGES_ERR_STATE);
    render(r, 128, 128);
    ages_mus_command stop = {};
    stop.player = r.player;
    stop.kind = AGES_MUS_CMD_STOP;
    stop.quantize = AGES_MUS_QUANT_BEAT;
    stop.tag = 7;
    CHECK(r.api->player_post(r.ctx, &stop, 1) == AGES_OK);
    render(r, 2 * kQuarter, 480);
    const ages_mus_event* cue = find(r, AGES_MUS_EVENT_CUE);
    CHECK(cue && cue->tag == 7 && close_to(cue->frame, kQuarter));
    ages_mus_player_state state = {};
    state.size = sizeof state;
    state.version = AGES_MUS_PLAYER_STATE_VERSION;
    CHECK(r.api->player_state(r.ctx, &r.player, 1, &state) == AGES_OK);
    CHECK(state.transport == AGES_MUS_TRANSPORT_STOPPED && state.tick == 0);
    CHECK(r.api->player_destroy(r.ctx, r.player) == AGES_OK);
    CHECK(r.api->player_destroy(r.ctx, r.player) == AGES_ERR_INVALID_HANDLE);
    CHECK(r.api->song_unregister(r.ctx, 1) == AGES_OK);
    close_rig(r);
}

void lookahead_matches_render()
{
    Rig r;
    open_rig(r);
    make_player(r, AGES_MUS_PLAYER_AUTOPLAY);
    render(r, 100, 100);  // leaves a surplus
    ages_mus_event ahead[64];
    uint32_t n = 0;
    uint64_t base = 0;
    CHECK(r.api->player_lookahead(r.ctx, r.player, kQuarter + 4800, 1u << AGES_MUS_EVENT_NOTE_ON, ahead, 64, &n,
                                       &base) == AGES_OK);
    CHECK(base == 100 && n == 1);
    render(r, kQuarter + 4800, 512);
    const ages_mus_event* second = find(r, AGES_MUS_EVENT_NOTE_ON, 1);
    CHECK(second && n == 1 && second->frame == base + ahead[0].frame);
    close_rig(r);
}

void pattern_steps()
{
    Rig r;
    open_rig(r);
    ages_mus_pattern_row row = {};
    row.note = 36;
    row.velocity = 100;
    row.on_mask = 0x5;  // steps 0 and 2
    ages_mus_pattern_desc pattern = {};
    pattern.size = sizeof pattern;
    pattern.version = AGES_MUS_PATTERN_DESC_VERSION;
    pattern.rows = &row;
    pattern.row_count = 1;
    pattern.page_count = 1;
    pattern.steps_per_page = 4;
    pattern.step_unit = AGES_MUS_QUANT_8TH;
    pattern.flags = AGES_MUS_PATTERN_LOOP;
    CHECK(r.api->pattern_register(r.ctx, 5, &pattern) == AGES_OK);
    make_player(r, 0);
    ages_mus_command commands[2] = {};
    commands[0].player = commands[1].player = r.player;
    commands[0].kind = AGES_MUS_CMD_SET_PATTERN;
    commands[0].bits = 5;
    commands[1].kind = AGES_MUS_CMD_PLAY;
    CHECK(r.api->player_post(r.ctx, commands, 2) == AGES_OK);
    CHECK(r.api->pattern_unregister(r.ctx, 5) == AGES_ERR_STATE);
    render(r, kQuarter - 600, 333);
    uint32_t low = 0;
    for (const ages_mus_event& e : r.seen)
        low += e.kind == AGES_MUS_EVENT_NOTE_ON && e.bits == 36;
    CHECK(low == 1);
    close_rig(r);
}

void state_round_trip()
{
    Rig a;
    open_rig(a);
    make_player(a, AGES_MUS_PLAYER_AUTOPLAY);
    render(a, 10000, 441);
    std::vector<uint8_t> blob;
    const ages_writer writer = {&blob, [](void* user, const void* data, uint64_t size) -> ages_result {
                                    auto* out = static_cast<std::vector<uint8_t>*>(user);
                                    const uint8_t* bytes = static_cast<const uint8_t*>(data);
                                    out->insert(out->end(), bytes, bytes + size);
                                    return AGES_OK;
                                }};
    CHECK(a.desc->state_save(a.ctx, &writer) == AGES_OK);

    Rig b;
    open_rig(b);
    CHECK(b.desc->state_load(b.ctx, blob.data(), blob.size()) == AGES_OK);
    b.player = a.player;
    b.frames = a.frames;
    a.seen.clear();
    render(a, 2 * kQuarter, 512);
    render(b, 2 * kQuarter, 512);
    CHECK(!a.seen.empty() && same(a, b));
    blob[blob.size() / 2] ^= 1;
    CHECK(b.desc->state_load(b.ctx, blob.data(), blob.size()) == AGES_ERR_CORRUPT_DATA);
    close_rig(a);
    close_rig(b);
}

}  // namespace

int main()
{
    notes_and_split();
    quantized_stop_and_holds();
    lookahead_matches_render();
    pattern_steps();
    state_round_trip();
    printf("ages_music notes: ok\n");
    return 0;
}
