/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only check of the move contract headers (native/tests/headers/check_move_headers.sh).
 * The system's tests may include its derived header; nothing here is derived. */
#include "ages/ages_move.h"
#include "ages/epic/ages_move_defs.h"
#include <stddef.h>

/* 8-byte fields must sit on 8-byte offsets (ARCHITECTURE section 2). */
AGES_STATIC_ASSERT(offsetof(ages_move_mode_desc, settings) % 8 == 0, "settings");
AGES_STATIC_ASSERT(offsetof(ages_move_curve_desc, samples) % 8 == 0, "samples");
AGES_STATIC_ASSERT(offsetof(ages_move_world_desc, tick_seconds) % 8 == 0, "tick_seconds");
AGES_STATIC_ASSERT(offsetof(ages_move_character_desc, set_id) % 8 == 0, "set_id");
AGES_STATIC_ASSERT(offsetof(ages_move_input, base_body) % 8 == 0, "base_body");
AGES_STATIC_ASSERT(offsetof(ages_move_command, params) % 8 == 0, "params");
AGES_STATIC_ASSERT(offsetof(ages_move_hit, body) % 8 == 0, "hit body");
AGES_STATIC_ASSERT(offsetof(ages_move_query_result, hits) % 8 == 0, "hits");
AGES_STATIC_ASSERT(offsetof(ages_move_sync_state, base_body) % 8 == 0, "sync base_body");
AGES_STATIC_ASSERT(offsetof(ages_move_event, hit) % 8 == 0, "event hit");
AGES_STATIC_ASSERT(offsetof(ages_move_move_to_params, target_body) % 8 == 0, "target_body");
AGES_STATIC_ASSERT(offsetof(ages_move_radial_impulse_params, location_body) % 8 == 0, "location_body");
/* RANGE packets stay small and are passed by pointer (BC1064). */
AGES_STATIC_ASSERT(sizeof(ages_move_world) == 8, "handle by value");

int ages_move_contract_check(void);
int ages_move_contract_check(void)
{
    ages_move_api api;
    api.size = (uint32_t)sizeof api;
    api.version = AGES_MOVE_API_MINOR;
    return (int)api.size;
}
