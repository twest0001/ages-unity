/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only C check of the motion contract headers: the public header and
 * the derived settings header both compile as C with the layouts they assert.
 * The system's tests may include its derived header; nothing here is derived. */
#include "ages/ages_motion.h"
#include "ages/epic/ages_motion_defs.h"
#include <stddef.h>

/* 8-byte fields must sit on 8-byte offsets (ARCHITECTURE section 2). */
AGES_STATIC_ASSERT(offsetof(ages_inertializer_desc, settings) % 8 == 0, "inertializer settings");
AGES_STATIC_ASSERT(offsetof(ages_mm_character_desc, settings) % 8 == 0, "character settings");
AGES_STATIC_ASSERT(offsetof(ages_pose_warper_desc, orientation_settings) % 8 == 0, "orientation settings");
AGES_STATIC_ASSERT(offsetof(ages_pose_warper_desc, stride_settings) % 8 == 0, "stride settings");
AGES_STATIC_ASSERT(offsetof(ages_mm_schema_desc, channels) % 8 == 0, "channels");
AGES_STATIC_ASSERT(offsetof(ages_mm_database_desc, entries) % 8 == 0, "entries");

int ages_motion_contract_check(void);
int ages_motion_contract_check(void)
{
    ages_motion_api api;
    api.size = (uint32_t)sizeof api;
    api.version = AGES_MOTION_API_MINOR;
    return (int)api.size;
}
