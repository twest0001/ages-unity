// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Song loading through the public table: tempo and signature changes, sections,
// position conversion, bad input, leaks.
#include <stdint.h>
#include <string.h>
#include <vector>

#include "ages/ages_music.h"
#include "tests/test_support.hpp"

AGES_EXTERN_C const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace {

using Bytes = std::vector<uint8_t>;

bool near(double a, double b) { return a - b < 1.0e-6 && b - a < 1.0e-6; }

void put_var(Bytes& out, uint32_t value)
{
    uint8_t digits[4];
    int n = 0;
    do {
        digits[n++] = value & 0x7F;
        value >>= 7;
    } while (value && n < 4);
    while (n--) out.push_back((uint8_t)(digits[n] | (n ? 0x80 : 0)));
}

void put_be(Bytes& out, uint32_t value, int bytes)
{
    while (bytes--) out.push_back((uint8_t)(value >> (8 * bytes)));
}

// One track chunk under construction; times are file ticks since the start.
struct Track {
    Bytes data;
    uint32_t now = 0;

    void event(uint32_t at, const Bytes& body)
    {
        put_var(data, at - now);
        now = at;
        data.insert(data.end(), body.begin(), body.end());
    }
    void text(uint32_t at, uint8_t type, const char* s)
    {
        Bytes body = {0xFF, type};
        put_var(body, (uint32_t)strlen(s));
        body.insert(body.end(), s, s + strlen(s));
        event(at, body);
    }
};

Bytes smf(std::vector<Track> tracks, uint32_t end)
{
    Bytes out = {'M', 'T', 'h', 'd'};
    put_be(out, 6, 4);
    put_be(out, 1, 2);
    put_be(out, (uint32_t)tracks.size(), 2);
    put_be(out, 480, 2);
    for (Track& t : tracks) {
        t.event(end, {0xFF, 0x2F, 0x00});
        out.insert(out.end(), {'M', 'T', 'r', 'k'});
        put_be(out, (uint32_t)t.data.size(), 4);
        out.insert(out.end(), t.data.begin(), t.data.end());
    }
    return out;
}

// Bar 1 and 2 in 4/4 (120 then 240 bpm), bar 3 in 3/4; 960-tick bars start at
// 0, 3840 and 7680, and the song ends at 10560.
Bytes test_song()
{
    Track conductor;
    conductor.event(0, {0xFF, 0x51, 0x03, 0x07, 0xA1, 0x20});
    conductor.event(0, {0xFF, 0x58, 0x04, 0x04, 0x02, 0x18, 0x08});
    conductor.event(1920, {0xFF, 0x51, 0x03, 0x03, 0xD0, 0x90});
    conductor.event(3840, {0xFF, 0x58, 0x04, 0x03, 0x02, 0x18, 0x08});
    Track sections;
    sections.text(0, 0x03, "SECTIONS");
    sections.text(0, 0x01, "Intro");
    sections.text(1920, 0x01, "Main");
    Track lead;
    lead.text(0, 0x03, "Lead");
    lead.event(0, {0x90, 60, 100});
    lead.event(480, {60, 0}); // running status, velocity 0 = note-off
    return smf({conductor, sections, lead}, 5280);
}

ages_mus_song_desc desc_of(const Bytes& midi)
{
    ages_mus_song_desc d = {};
    d.size = sizeof d;
    d.version = AGES_MUS_SONG_DESC_VERSION;
    d.midi = midi.data();
    d.midi_bytes = midi.size();
    return d;
}

void test_song_maps(const ages_mus_api* api, ages_plugin_ctx* ctx)
{
    const Bytes midi = test_song();
    const ages_mus_song_desc desc = desc_of(midi);
    CHECK(api->song_register(ctx, 1, &desc) == AGES_OK);

    ages_mus_song_info info = {};
    info.size = sizeof info;
    info.version = AGES_MUS_SONG_INFO_VERSION;
    CHECK(api->song_info(ctx, 1, &info) == AGES_OK);
    CHECK(info.length_ticks == 10560);
    CHECK(near(info.length_ms, 3750.0));
    CHECK(info.length_bars == 3.0f);
    CHECK(info.track_count == 3 && info.section_count == 2 && info.tempo_count == 2 && info.signature_count == 2);

    ages_mus_track_info tracks[3];
    uint32_t total = 0;
    CHECK(api->song_tracks(ctx, 1, 0, 3, tracks, &total) == AGES_OK && total == 3);
    CHECK(!strcmp(tracks[2].name, "Lead") && tracks[2].note_count == 1 && tracks[2].min_note == 60);

    ages_mus_marker markers[2];
    CHECK(api->song_markers(ctx, 1, AGES_MUS_MARKER_SECTION, 0, 2, markers, &total) == AGES_OK && total == 2);
    CHECK(!strcmp(markers[1].name, "Main") && markers[1].tick == 3840 && near(markers[1].ms, 2000.0));
    CHECK(markers[0].length_ticks == 3840 && markers[1].length_ticks == 10560 - 3840);

    const ages_mus_position positions[2] = {{AGES_MUS_UNIT_BAR_BEAT, 3, 2.0}, {AGES_MUS_UNIT_MS, 0, 2500.0}};
    ages_mus_time times[2];
    CHECK(api->song_convert(ctx, 1, positions, 2, times) == AGES_OK);
    CHECK(times[0].tick == 8640 && near(times[0].ms, 3250.0) && times[0].section == 1);
    CHECK(times[1].tick == 5760 && times[1].bar == 2 && times[1].beat == 3.0f);

    CHECK(api->song_unregister(ctx, 1) == AGES_OK);
    CHECK(api->song_unregister(ctx, 1) == AGES_ERR_NOT_FOUND);
}

void test_bad_input(const ages_mus_api* api, ages_plugin_ctx* ctx)
{
    const Bytes midi = test_song();
    // Every truncation is refused without a crash.
    for (size_t n = 0; n < midi.size(); ++n) {
        const Bytes cut(midi.begin(), midi.begin() + (long)n);
        ages_mus_song_desc desc = desc_of(cut);
        if (!n) desc.midi = midi.data(); // an empty vector may give null, which means "bare clock"
        CHECK(api->song_register(ctx, 2, &desc) == AGES_ERR_CORRUPT_DATA);
    }
    // A bare clock.
    ages_mus_song_desc bare = desc_of(midi);
    bare.midi = nullptr;
    bare.midi_bytes = 0;
    bare.default_bpm = 100.0f;
    CHECK(api->song_register(ctx, 3, &bare) == AGES_OK);
}

} // namespace

int main()
{
    TestHost host;
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    CHECK(desc);
    ages_plugin_ctx* ctx = nullptr;
    CHECK(desc->init(&host.api, &ctx) == AGES_OK);
    const ages_mus_api* api = static_cast<const ages_mus_api*>(desc->api);
    test_song_maps(api, ctx);
    test_bad_input(api, ctx);
    desc->shutdown(ctx); // frees the song still registered
    CHECK(host.live == 0);
    printf("ages_music maps: ok\n");
    return 0;
}
