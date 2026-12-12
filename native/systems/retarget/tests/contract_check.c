/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only C check of the retarget contract headers: the public header and
 * the derived settings header both compile as C with the layouts they assert.
 * The system's tests may include its derived header; nothing here is derived. */
#include "ages/ages_retarget.h"
#include "ages/epic/ages_retarget_defs.h"
#include <stddef.h>

/* 8-byte fields must sit on 8-byte offsets (ARCHITECTURE section 2). */
AGES_STATIC_ASSERT(offsetof(ages_rig_solver_desc, settings) % 8 == 0, "solver settings");
AGES_STATIC_ASSERT(offsetof(ages_retarget_op_desc, settings) % 8 == 0, "op settings");
AGES_STATIC_ASSERT(offsetof(ages_fbik_settings, goals) % 8 == 0, "fbik goals");
AGES_STATIC_ASSERT(offsetof(ages_rt_fk_chains_settings, chains) % 8 == 0, "fk chains");
AGES_STATIC_ASSERT(offsetof(ages_body_mover_settings, goals) % 8 == 0, "body mover goals");
AGES_STATIC_ASSERT(offsetof(ages_rt_stride_warping_settings, direction_chain) % 8 == 0, "direction_chain");
AGES_STATIC_ASSERT(offsetof(ages_rt_floor_chain, toes) % 8 == 0, "floor toes");

int ages_retarget_contract_check(void);
int ages_retarget_contract_check(void)
{
    ages_retarget_api api;
    api.size = (uint32_t)sizeof api;
    api.version = AGES_RETARGET_API_MINOR;
    return (int)api.size;
}
