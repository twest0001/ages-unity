// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A bare 120 bpm clock: beats land on their frames at 44.1 and 48 kHz, and
// pause, continue, seek, loop and speed behave.
#include "tests/music_fixture.hpp"

using namespace mus_test;

namespace {

struct Run {
    Fixture f;
    ages_mus_player p = {};
    std::vector<ages_mus_event> events;  // frames made absolute
    uint64_t frames = 0;

    void render(uint32_t count)
    {
        float out[2 * 441];
        ages_mus_event batch[64];
        while (count) {
            const uint32_t n = count < 441 ? count : 441;
            uint32_t got = 0;
            f.render(p, out, n, batch, 64, &got);
            CHECK(got <= 64);
            for (uint32_t i = 0; i < got; ++i) {
                batch[i].frame += (uint32_t)frames;
                events.push_back(batch[i]);
            }
            frames += n;
            count -= n;
        }
    }
    uint32_t count(int32_t kind) const
    {
        uint32_t n = 0;
        for (const ages_mus_event& e : events) n += e.kind == kind;
        return n;
    }
    ages_mus_player_state state()
    {
        ages_mus_player_state s = {};
        s.size = sizeof s;
        s.version = AGES_MUS_PLAYER_STATE_VERSION;
        CHECK(f.api->player_state(f.ctx, &p, 1, &s) == AGES_OK);
        return s;
    }
    void post(int32_t kind, uint32_t index = 0, uint64_t bits = 0, float value = 0.0f)
    {
        const ages_mus_command c = command(p, kind, AGES_MUS_QUANT_NONE, index, bits, value);
        CHECK(f.api->player_post(f.ctx, &c, 1) == AGES_OK);
    }
};

void run(uint32_t rate)
{
    Run r;
    CHECK(r.f.add_song(1, Bytes()) == AGES_OK);
    ages_mus_player_desc d = {};
    d.size = sizeof d;
    d.version = AGES_MUS_PLAYER_DESC_VERSION;
    d.song_id = 1;
    d.sample_rate = rate;
    d.flags = AGES_MUS_PLAYER_AUTOPLAY;
    CHECK(r.f.api->player_create(r.f.ctx, &d, &r.p) == AGES_OK);

    r.render(4 * rate - 200);  // eight beats, two bars; the ninth falls just after
    uint32_t beat = 0;
    for (const ages_mus_event& e : r.events) {
        if (e.kind != AGES_MUS_EVENT_BEAT) continue;
        const uint32_t wanted = beat * (rate / 2);
        CHECK(e.frame + 128 > wanted && e.frame < wanted + 128);
        CHECK(e.index == beat % 4 + 1);
        ++beat;
    }
    CHECK(beat == 8);

    r.post(AGES_MUS_CMD_PAUSE);
    r.render(256);
    const ages_mus_player_state paused = r.state();
    r.events.clear();
    r.render(rate);
    CHECK(r.count(AGES_MUS_EVENT_BEAT) == 0 && r.state().tick == paused.tick);
    CHECK(paused.transport == AGES_MUS_TRANSPORT_PAUSED);
    r.post(AGES_MUS_CMD_CONTINUE);
    r.render(rate);
    CHECK(r.count(AGES_MUS_EVENT_BEAT) == 2);

    r.post(AGES_MUS_CMD_SEEK, AGES_MUS_UNIT_BAR_BEAT, 10, 1.0f);
    r.render(256);
    CHECK(r.state().bar == 10);

    r.post(AGES_MUS_CMD_SEEK, AGES_MUS_UNIT_TICK, 0);
    r.post(AGES_MUS_CMD_SET_LOOP, 0, (uint64_t)3840 << 32);
    r.events.clear();
    r.render(5 * rate);  // two and a half one-bar loops
    CHECK(r.count(AGES_MUS_EVENT_LOOP) == 2 && r.state().tick < 3840);

    r.post(AGES_MUS_CMD_SET_SPEED, 0, 0, 2.0f);
    r.render(256);
    r.events.clear();
    r.render(rate);
    CHECK(r.count(AGES_MUS_EVENT_BEAT) == 4);
    r.f.shutdown();
}

}  // namespace

int main()
{
    run(44100);
    run(48000);
    printf("ages_music clock: ok\n");
    return 0;
}
