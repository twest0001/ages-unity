// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Damaged MIDI files through song_register; those that pass are played. Seeded.
// Meant to run under ASan and UBSan. Argument: iterations.
#include <stdlib.h>

#include "ages/core/rng.hpp"
#include "tests/music_fixture.hpp"

using namespace mus_test;

int main(int argc, char** argv)
{
    const long iterations = argc > 1 ? atol(argv[1]) : 20000;
    Fixture f;
    const Bytes good = test_midi();
    ages::Rng rng(1);
    long passed = 0;
    for (long i = 0; i < iterations; ++i) {
        Bytes midi = good;
        for (uint32_t n = 1 + rng.next_below(6); n; --n) midi[rng.next_below((uint32_t)midi.size())] = (uint8_t)rng.next();
        if (rng.next_below(8) == 0) midi.resize(1 + rng.next_below((uint32_t)midi.size()));
        if (f.add_song(1, midi) != AGES_OK) continue;
        ++passed;
        const ages_mus_player p = f.player(1);
        float audio[2 * 512];
        ages_mus_event events[64];
        for (int k = 0; k < 4; ++k) f.render(p, audio, 512, events, 64, nullptr);
        CHECK(f.api->player_destroy(f.ctx, p) == AGES_OK);
        CHECK(f.api->song_unregister(f.ctx, 1) == AGES_OK);
    }
    f.shutdown();
    printf("ages_music fuzz_midi: ok (%ld of %ld accepted)\n", passed, iterations);
    return 0;
}
