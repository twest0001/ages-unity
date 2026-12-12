// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The plugin through its public table, a small looping song and a render helper.
#ifndef AGES_MUSIC_TESTS_FIXTURE_HPP
#define AGES_MUSIC_TESTS_FIXTURE_HPP

#include <stdint.h>
#include <string.h>
#include <vector>

#include "ages/ages_music.h"
#include "tests/test_support.hpp"

AGES_EXTERN_C const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace mus_test {

using Bytes = std::vector<uint8_t>;

// Format 0, 960 ticks per quarter, 140 bpm, two bars of quarter notes.
inline Bytes test_midi()
{
    Bytes track = {0x00, 0xFF, 0x51, 0x03, 0x06, 0x8A, 0x1B};
    for (int i = 0; i < 8; ++i) {
        const uint8_t note = (uint8_t)(60 + i);
        const uint8_t pair[] = {0x00, 0x90, note, 100, 0x87, 0x40, 0x80, note, 0};
        track.insert(track.end(), pair, pair + sizeof pair);
    }
    const uint8_t end[] = {0x00, 0xFF, 0x2F, 0x00};
    track.insert(track.end(), end, end + sizeof end);
    Bytes out = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0x03, 0xC0, 'M', 'T', 'r', 'k', 0, 0};
    out.push_back((uint8_t)(track.size() >> 8));
    out.push_back((uint8_t)track.size());
    out.insert(out.end(), track.begin(), track.end());
    return out;
}

struct Fixture {
    TestHost host;
    const ages_plugin_desc* desc = nullptr;
    const ages_mus_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;

    Fixture()
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc);
        api = static_cast<const ages_mus_api*>(desc->api);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
    }
    void shutdown()
    {
        desc->shutdown(ctx);
        ctx = nullptr;
        CHECK(host.live == 0);
    }
    ages_result add_song(uint64_t id, const Bytes& midi)
    {
        ages_mus_song_desc d = {};
        d.size = sizeof d;
        d.version = AGES_MUS_SONG_DESC_VERSION;
        d.midi = midi.data();
        d.midi_bytes = midi.size();
        d.flags = AGES_MUS_SONG_LOOP;
        return api->song_register(ctx, id, &d);
    }
    ages_mus_player player(uint64_t song)
    {
        ages_mus_player_desc d = {};
        d.size = sizeof d;
        d.version = AGES_MUS_PLAYER_DESC_VERSION;
        d.song_id = song;
        d.sample_rate = 48000;
        d.flags = AGES_MUS_PLAYER_AUTOPLAY;
        ages_mus_player p = {};
        CHECK(api->player_create(ctx, &d, &p) == AGES_OK);
        return p;
    }
    // Render `frames` of stereo; events are appended to `events` if given.
    int32_t render(ages_mus_player p, float* out, uint32_t frames, ages_mus_event* events, uint32_t capacity,
                   uint32_t* count)
    {
        ages_mus_render_item item = {};
        item.player = p;
        item.out = out;
        item.out_channels = 2;
        ages_mus_render_packet packet = {};
        packet.size = sizeof packet;
        packet.version = AGES_MUS_RENDER_PACKET_VERSION;
        packet.items = &item;
        packet.events = events;
        packet.item_count = 1;
        packet.frames = frames;
        packet.events_per_item = events ? capacity : 0;
        CHECK(api->render_range(ctx, &packet, 0, 1) == AGES_OK);
        if (count) *count = item.event_count;
        return item.status;
    }
    Bytes save()
    {
        Bytes blob;
        const ages_writer writer = {&blob, [](void* user, const void* data, uint64_t size) -> ages_result {
                                        auto* out = static_cast<Bytes*>(user);
                                        const uint8_t* bytes = static_cast<const uint8_t*>(data);
                                        out->insert(out->end(), bytes, bytes + size);
                                        return AGES_OK;
                                    }};
        CHECK(desc->state_save(ctx, &writer) == AGES_OK);
        return blob;
    }
};

inline ages_mus_command command(ages_mus_player p, int32_t kind, int32_t quantize = AGES_MUS_QUANT_NONE,
                                uint32_t index = 0, uint64_t bits = 0, float value = 0.0f)
{
    ages_mus_command c = {};
    c.player = p;
    c.kind = kind;
    c.quantize = quantize;
    c.index = index;
    c.bits = bits;
    c.value = value;
    return c;
}

}  // namespace mus_test

#endif
