/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* anim_headers_check.c - compile check for the animation contract headers.
 * Built as C11 and as C++17 (gcc, clang, MinGW) with -Wall -Wextra -Wpedantic
 * -Wpadded -Werror: any implicit padding or size drift fails the build. The
 * AGES_ASSERT_SIZE lines in the headers pin every struct size. The derived
 * settings headers (ages/epic/ages_{retarget,motion}_defs.h) are checked by each
 * system's tests/contract_check.c, which check_anim_headers.sh compiles too.
 * Our own code. */
#include "ages/ages_anim.h"     /* native/systems/anim/include */
#include "ages/ages_retarget.h" /* native/systems/retarget/include */
#include "ages/ages_motion.h"   /* native/systems/motion/include */
#include <stddef.h>

/* 8-byte fields must sit on 8-byte offsets (ages_abi.h layout rule). */
#define CHECK_ALIGN8(T, f) AGES_STATIC_ASSERT(offsetof(T, f) % 8 == 0, #T "." #f " not 8-aligned")
CHECK_ALIGN8(ages_asset_header, total_size);
CHECK_ALIGN8(ages_skeleton_desc, parents);
CHECK_ALIGN8(ages_clip_desc, frames);
CHECK_ALIGN8(ages_clip_desc, events);
CHECK_ALIGN8(ages_clip_desc, curve_name_ids);
/* Appended fields must not move the 1.0 layout. */
AGES_STATIC_ASSERT(offsetof(ages_clip_desc, curve_name_ids) == 88, "ages_clip_desc 1.0 layout moved");
CHECK_ALIGN8(ages_clip_info, compressed_bytes);
CHECK_ALIGN8(ages_anim_frame, players);
CHECK_ALIGN8(ages_anim_frame, event_counts);
CHECK_ALIGN8(ages_rig_desc, excluded_bones);
CHECK_ALIGN8(ages_retargeter_desc, ops);
CHECK_ALIGN8(ages_retarget_frame, target_curve_counts);
CHECK_ALIGN8(ages_ik_frame, world_from_model);
CHECK_ALIGN8(ages_retarget_bake_desc, target_skeleton);

int ages_anim_headers_check(void);
int ages_anim_headers_check(void)
{
    ages_anim_api a; ages_retarget_api r; ages_motion_api m;
    a.size = (uint32_t)sizeof a; r.size = (uint32_t)sizeof r; m.size = (uint32_t)sizeof m;
    return (int)(a.size + r.size + m.size) + (int)ages_name_id("pelvis");
}
