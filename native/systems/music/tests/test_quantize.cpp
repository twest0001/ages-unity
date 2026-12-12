// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Every quantize unit lands on its boundary in 4/4, with and without at_frame,
// and units count from the downbeat across a signature change and a loop point.
#include "tests/music_fixture.hpp"

using namespace mus_test;

namespace {

// One bar of 3/4, then two of 4/4, no tempo (so 120 bpm).
Bytes signature_change_midi()
{
    const Bytes track = {0x00, 0xFF, 0x58, 0x04, 3, 2, 24, 8,          // 3/4 at tick 0
                         0x96, 0x40, 0xFF, 0x58, 0x04, 4, 2, 24, 8,    // 4/4 at tick 2880
                         0xBC, 0x00, 0xFF, 0x2F, 0x00};                // end at tick 10560
    Bytes out = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0x03, 0xC0, 'M', 'T', 'r', 'k', 0, 0, 0};
    out.push_back((uint8_t)track.size());
    out.insert(out.end(), track.begin(), track.end());
    return out;
}

// The tick of the CUE of a command posted just after tick 0 of `song` (looped).
int32_t cue_tick(int32_t quantize, uint64_t at_frame, const Bytes& song = Bytes())
{
    Fixture f;
    CHECK(f.add_song(1, song) == AGES_OK);
    const ages_mus_player p = f.player(1);
    std::vector<float> out(2 * 4800);
    ages_mus_event events[128];
    uint32_t n = 0;
    f.render(p, out.data(), 100, events, 128, &n);
    ages_mus_command c = command(p, AGES_MUS_CMD_SET_SPEED, quantize, 0, 0, 1.0f);
    c.tag = 9;
    c.at_frame = at_frame;
    CHECK(f.api->player_post(f.ctx, &c, 1) == AGES_OK);
    int32_t tick = -1;
    for (int block = 0; block < 100 && tick < 0; ++block) {
        f.render(p, out.data(), 4800, events, 128, &n);
        CHECK(n <= 128);
        for (uint32_t i = 0; i < n; ++i)
            if (events[i].kind == AGES_MUS_EVENT_CUE && events[i].tag == 9) tick = events[i].tick;
    }
    f.shutdown();
    return tick;
}

}  // namespace

int main()
{
    const int32_t wanted[][2] = {
        {AGES_MUS_QUANT_BAR, 3840},          {AGES_MUS_QUANT_BEAT, 960},
        {AGES_MUS_QUANT_32ND, 120},          {AGES_MUS_QUANT_16TH, 240},
        {AGES_MUS_QUANT_8TH, 480},           {AGES_MUS_QUANT_QUARTER, 960},
        {AGES_MUS_QUANT_HALF, 1920},         {AGES_MUS_QUANT_WHOLE, 3840},
        {AGES_MUS_QUANT_DOTTED_16TH, 360},   {AGES_MUS_QUANT_DOTTED_8TH, 720},
        {AGES_MUS_QUANT_DOTTED_QUARTER, 1440}, {AGES_MUS_QUANT_DOTTED_HALF, 2880},
        {AGES_MUS_QUANT_DOTTED_WHOLE, 3840}, // clipped to the bar
        {AGES_MUS_QUANT_16TH_TRIPLET, 160},  {AGES_MUS_QUANT_8TH_TRIPLET, 320},
        {AGES_MUS_QUANT_QUARTER_TRIPLET, 640}, {AGES_MUS_QUANT_HALF_TRIPLET, 1280},
        {AGES_MUS_QUANT_SECTION, 3840},      // no sections: the next bar
    };
    for (const auto& unit : wanted) CHECK(cue_tick(unit[0], 0) == unit[1]);
    // Held until frame 48000 (tick 1920), then the next bar.
    CHECK(cue_tick(AGES_MUS_QUANT_BAR, 48000) == 3840);
    CHECK(cue_tick(AGES_MUS_QUANT_HALF, 60000) == 3840);

    const Bytes changing = signature_change_midi();
    CHECK(cue_tick(AGES_MUS_QUANT_BAR, 0, changing) == 2880);
    CHECK(cue_tick(AGES_MUS_QUANT_WHOLE, 0, changing) == 2880);  // clipped to the 3/4 bar
    CHECK(cue_tick(AGES_MUS_QUANT_HALF, 0, changing) == 1920);
    // Held until tick 3200, in the first 4/4 bar, whose downbeat is 2880.
    CHECK(cue_tick(AGES_MUS_QUANT_BAR, 80000, changing) == 6720);
    CHECK(cue_tick(AGES_MUS_QUANT_HALF, 80000, changing) == 4800);
    // Two bars at 140 bpm, held into the second: the next bar is the loop point,
    // so the command applies at the wrap and reports the loop start.
    CHECK(cue_tick(AGES_MUS_QUANT_BAR, 96000, test_midi()) == 0);
    printf("ages_music quantize: ok\n");
    return 0;
}
