/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Compile check of the audiograph contract header (C11 and C++17). */
#include "ages/ages_audiograph.h"

AGES_STATIC_ASSERT(sizeof(ages_ag_instance) == 8, "handle");
AGES_STATIC_ASSERT(AGES_AG_MAX_BLOCK_FRAMES % AGES_AG_BLOCK_ALIGN == 0, "block align");

int ages_audiograph_headers_check(void);
int ages_audiograph_headers_check(void)
{
    ages_ag_api api;
    ages_ag_render_packet packet;
    api.size = (uint32_t)sizeof api;
    packet.size = (uint32_t)sizeof packet;
    return (int)(api.size + packet.size + ages_name_id("ages.osc.sine.audio"));
}
