// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// player_post, player_state and player_lookahead while another thread renders.
// Meant to run under TSan too; the sequence-locked copies are expected reports to
// review, not to ignore wholesale.
#include <thread>

#include "tests/music_fixture.hpp"

using namespace mus_test;

int main()
{
    Fixture f;
    CHECK(f.add_song(1, test_midi()) == AGES_OK);
    const ages_mus_player p = f.player(1);
    bool stop = false;
    std::thread audio([&] {
        float out[2 * 256];
        ages_mus_event events[64];
        while (!__atomic_load_n(&stop, __ATOMIC_ACQUIRE)) {
            f.render(p, out, 256, events, 64, nullptr);
            std::this_thread::yield();
        }
    });
    for (uint32_t i = 0; i < 20000; ++i) {
        const ages_mus_command c =
            command(p, AGES_MUS_CMD_TRACK_GAIN, i % 2 ? AGES_MUS_QUANT_16TH : AGES_MUS_QUANT_NONE, 0, 0, 0.5f);
        const ages_result posted = f.api->player_post(f.ctx, &c, 1);
        CHECK(posted == AGES_OK || posted == AGES_ERR_BUFFER_TOO_SMALL);
        ages_mus_player_state state = {};
        state.size = sizeof state;
        state.version = AGES_MUS_PLAYER_STATE_VERSION;
        const ages_result read = f.api->player_state(f.ctx, &p, 1, &state);
        CHECK(read == AGES_OK || read == AGES_ERR_STATE);
        if (read == AGES_OK) CHECK(state.bar >= 1 && state.bar <= 3 && state.queue_used <= state.queue_capacity);
        if (i % 100 == 0) {
            ages_mus_event ahead[32];
            uint32_t n = 0;
            uint64_t base = 0;
            const ages_result looked = f.api->player_lookahead(f.ctx, p, 4800, 1u << AGES_MUS_EVENT_BEAT, ahead, 32,
                                                               &n, &base);
            CHECK(looked == AGES_OK || looked == AGES_ERR_STATE);
        }
    }
    __atomic_store_n(&stop, true, __ATOMIC_RELEASE);
    audio.join();
    f.shutdown();
    printf("ages_music concurrency: ok\n");
    return 0;
}
