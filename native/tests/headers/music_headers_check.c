/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Compile check of the music contract header (C11 and C++17). */
#include "ages/ages_music.h"

AGES_STATIC_ASSERT(sizeof(ages_mus_player) == 8, "handle");
AGES_STATIC_ASSERT(AGES_MUS_TICKS_PER_QUARTER % 24 == 0, "triplets and dotted units are whole ticks");

int ages_music_headers_check(void);
int ages_music_headers_check(void)
{
    ages_mus_api api;
    ages_mus_render_packet packet;
    api.size = (uint32_t)sizeof api;
    packet.size = (uint32_t)sizeof packet;
    return (int)(api.size + packet.size);
}
