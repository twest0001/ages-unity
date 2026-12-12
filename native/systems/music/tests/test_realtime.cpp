// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// render_range must not allocate, free or call the host, with commands arriving,
// assets being released and the song looping.
#include <stdlib.h>

#include "tests/music_fixture.hpp"

using namespace mus_test;

namespace {
// volatile: the compiler thinks malloc and free cannot see these.
volatile bool g_rendering = false;
volatile long g_heap_calls = 0;
[[maybe_unused]] void count()
{
    if (g_rendering) g_heap_calls = g_heap_calls + 1;
}
}  // namespace

#ifndef _WIN32
// Linked with --wrap, so every call from the library objects (and the test host's
// allocator) lands here.
extern "C" {
void* __real_malloc(size_t);
void* __real_calloc(size_t, size_t);
void* __real_realloc(void*, size_t);
void __real_free(void*);
void* __wrap_malloc(size_t n)
{
    count();
    return __real_malloc(n);
}
void* __wrap_calloc(size_t n, size_t m)
{
    count();
    return __real_calloc(n, m);
}
void* __wrap_realloc(void* p, size_t n)
{
    count();
    return __real_realloc(p, n);
}
void __wrap_free(void* p)
{
    count();
    __real_free(p);
}
}
#endif

int main()
{
    Fixture f;
    const Bytes midi = test_midi();
    CHECK(f.add_song(1, midi) == AGES_OK);
    CHECK(f.add_song(2, midi) == AGES_OK);
    const ages_mus_player p = f.player(1);
    float audio[2 * 480];
    ages_mus_event events[64];
    for (uint32_t i = 0; i < 1000; ++i) {
        if (i % 97 == 0) {
            const ages_mus_command c[] = {
                command(p, AGES_MUS_CMD_SET_SONG, AGES_MUS_QUANT_BAR, 0, 1 + (i / 97) % 2),
                command(p, AGES_MUS_CMD_SEEK, AGES_MUS_QUANT_BEAT, AGES_MUS_UNIT_BAR_BEAT, 2, 1.0f),
                command(p, AGES_MUS_CMD_SET_PULSE, AGES_MUS_QUANT_NONE, 0, AGES_MUS_QUANT_8TH),
            };
            CHECK(f.api->player_post(f.ctx, c, 3) == AGES_OK);
        }
        g_rendering = true;
        f.render(p, audio, 480, events, 64, nullptr);
        g_rendering = false;
    }
    CHECK(g_heap_calls == 0);
    f.shutdown();
    printf("ages_music realtime: ok\n");
    return 0;
}
