/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Layout check for the replay contract headers (AGES own code). Compiles the public headers
 * as C11 and checks offsets the on-disk format and the C# bindings rely on. */
#include "ages/ages_replay.h"
#include "test_host.h"
#include <stddef.h>

AGES_STATIC_ASSERT(offsetof(ages_replay_file_summary, crc32) == 200, "summary crc offset");
AGES_STATIC_ASSERT(offsetof(ages_replay_head_fixed, space) == 40, "head space offset");
AGES_STATIC_ASSERT(offsetof(ages_replay_info, space) == 104, "info space offset");
AGES_STATIC_ASSERT(offsetof(ages_replay_recorder_desc, friendly_name) == 88, "recorder desc strings");
AGES_STATIC_ASSERT(offsetof(ages_replay_channel_write, values) == 16, "channel write view");
AGES_STATIC_ASSERT(sizeof(ages_replay_api) == 8 + 40 * 8, "api table entries");

int main(void)
{
    T_CHECK(AGES_REPLAY_FILE_MAGIC == AGES_FOURCC('A', 'G', 'R', 'P'));
    T_CHECK(AGES_REPLAY_MAX_CHANNELS <= 32u);
    return t_finish("replay_abi_layout");
}
