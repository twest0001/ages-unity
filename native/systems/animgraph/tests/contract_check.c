/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only C check of the animgraph contract header. */
#include "ages/ages_animgraph.h"
#include <stddef.h>

/* 8-byte fields must sit on 8-byte offsets (ARCHITECTURE section 2). */
AGES_STATIC_ASSERT(offsetof(ages_ag_node, asset) % 8 == 0, "node asset");
AGES_STATIC_ASSERT(offsetof(ages_animgraph_montage_cmd, montage) % 8 == 0, "montage command");
AGES_STATIC_ASSERT(offsetof(ages_animgraph_frame, instances) % 8 == 0, "frame instances");

int ages_animgraph_contract_check(void);
int ages_animgraph_contract_check(void)
{
    ages_animgraph_api api;
    api.size = (uint32_t)sizeof api;
    api.version = AGES_ANIMGRAPH_API_MINOR;
    return (int)api.size;
}
