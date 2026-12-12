// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The sampler through the public table: zone checks, pitch by zero crossings,
// release to silence, the envelope at two sample rates, stems and asset holds.
#include "tests/music_fixture.hpp"

using namespace mus_test;

namespace {

constexpr uint32_t kFrames = 4800;

// A 480 Hz sine, one second at 48 kHz.
std::vector<float> sine()
{
    std::vector<float> out(48000);
    const float table[] = {0.0f, 0.30902f, 0.58779f, 0.80902f, 0.95106f, 1.0f};
    for (size_t i = 0; i < out.size(); ++i) {
        // 100 frames per period, from a quarter wave with linear steps.
        const uint32_t p = (uint32_t)(i % 100);
        const uint32_t half = p % 50, q = half <= 25 ? half : 50 - half;
        const uint32_t at = q / 5;
        const float v = at >= 5 ? 1.0f : table[at] + (table[at + 1] - table[at]) * (float)(q % 5) / 5.0f;
        out[i] = p < 50 ? v : -v;
    }
    return out;
}

void register_assets(Fixture& f, const std::vector<float>& pcm)
{
    ages_mus_sample_desc s = {};
    s.size = sizeof s;
    s.version = AGES_MUS_SAMPLE_DESC_VERSION;
    s.frames = pcm.data();
    s.frame_count = pcm.size();
    s.channels = 1;
    s.sample_rate = 48000;
    s.format = AGES_MUS_PCM_F32;
    CHECK(f.api->sample_register(f.ctx, 10, &s) == AGES_OK);

    ages_mus_zone zone = {};
    zone.sample_id = 10;
    zone.root_note = 60;
    zone.max_note = 127;
    zone.max_velocity = 127;
    ages_mus_instrument_desc in = {};
    in.size = sizeof in;
    in.version = AGES_MUS_INSTRUMENT_DESC_VERSION;
    in.zones = &zone;
    in.zone_count = 1;
    CHECK(f.api->instrument_register(f.ctx, 20, &in) == AGES_OK);
    zone.sample_id = 11;
    CHECK(f.api->instrument_register(f.ctx, 21, &in) == AGES_ERR_NOT_FOUND);
    zone.sample_id = 10;
    zone.min_note = 5;
    zone.max_note = 4;
    CHECK(f.api->instrument_register(f.ctx, 21, &in) == AGES_ERR_INVALID_ARG);
    CHECK(f.api->sample_unregister(f.ctx, 10) == AGES_ERR_STATE);
}

ages_mus_player silent_song_player(Fixture& f, uint32_t rate)
{
    ages_mus_player_desc d = {};
    d.size = sizeof d;
    d.version = AGES_MUS_PLAYER_DESC_VERSION;
    d.sample_rate = rate;
    ages_mus_player p = {};
    CHECK(f.api->player_create(f.ctx, &d, &p) == AGES_OK);
    const ages_mus_command bind = command(p, AGES_MUS_CMD_BIND_TRACK, AGES_MUS_QUANT_NONE, 0, 20);
    CHECK(f.api->player_post(f.ctx, &bind, 1) == AGES_OK);
    return p;
}

std::vector<float> render(Fixture& f, ages_mus_player p, uint32_t frames)
{
    std::vector<float> out(2 * (size_t)frames);
    f.render(p, out.data(), frames, nullptr, 0, nullptr);
    return out;
}

uint32_t rising_crossings(const std::vector<float>& stereo)
{
    uint32_t n = 0;
    for (size_t i = 2; i < stereo.size(); i += 2) n += stereo[i - 2] <= 0.0f && stereo[i] > 0.0f;
    return n;
}

bool silent(const std::vector<float>& v)
{
    for (float x : v)
        if (x != 0.0f) return false;
    return true;
}

void note(Fixture& f, ages_mus_player p, int32_t kind, uint32_t pitch)
{
    const ages_mus_command c = command(p, kind, AGES_MUS_QUANT_NONE, 0, pitch | 127u << 8);
    CHECK(f.api->player_post(f.ctx, &c, 1) == AGES_OK);
}

}  // namespace

int main()
{
    const std::vector<float> pcm = sine();
    for (const uint32_t rate : {44100u, 48000u}) {
        Fixture f;
        register_assets(f, pcm);
        const ages_mus_player p = silent_song_player(f, rate);
        CHECK(silent(render(f, p, kFrames)));
        note(f, p, AGES_MUS_CMD_NOTE_ON, 60);
        // 0.1 s of a 480 Hz sample at its root note is 48 periods at either rate.
        const uint32_t tenth = rate / 10;
        const uint32_t root = rising_crossings(render(f, p, tenth));
        CHECK(root >= 46 && root <= 49);
        note(f, p, AGES_MUS_CMD_NOTE_OFF, 60);
        render(f, p, rate / 10);  // the default release is 5 ms
        CHECK(silent(render(f, p, kFrames)));
        note(f, p, AGES_MUS_CMD_NOTE_ON, 72);
        const uint32_t octave = rising_crossings(render(f, p, tenth));
        CHECK(octave >= 94 && octave <= 97);

        const ages_mus_command stem = command(p, AGES_MUS_CMD_STEM_PLAY, AGES_MUS_QUANT_NONE, AGES_MUS_STEM_LOOP, 10,
                                              1.0f);
        const ages_mus_command off = command(p, AGES_MUS_CMD_ALL_NOTES_OFF);
        CHECK(f.api->player_post(f.ctx, &off, 1) == AGES_OK);
        render(f, p, rate / 10);
        CHECK(f.api->player_post(f.ctx, &stem, 1) == AGES_OK);
        CHECK(!silent(render(f, p, 2 * rate)));  // looped past its one second
        const ages_mus_command stop = command(p, AGES_MUS_CMD_STEM_STOP);
        CHECK(f.api->player_post(f.ctx, &stop, 1) == AGES_OK);
        render(f, p, rate / 10);
        CHECK(silent(render(f, p, kFrames)));

        CHECK(f.api->instrument_unregister(f.ctx, 20) == AGES_ERR_STATE);
        CHECK(f.api->player_destroy(f.ctx, p) == AGES_OK);
        CHECK(f.api->instrument_unregister(f.ctx, 20) == AGES_OK);
        CHECK(f.api->sample_unregister(f.ctx, 10) == AGES_OK);
        f.shutdown();
    }
    printf("ages_music sampler: ok\n");
    return 0;
}
