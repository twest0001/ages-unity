/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* gplay_headers_check.c - compile check for the gplay contract headers.
 * Built as C11 and as C++17 (gcc, clang, MinGW) with -Wall -Wextra -Wpedantic
 * -Wpadded -Werror: any implicit padding or size drift fails the build. The
 * AGES_ASSERT_SIZE lines in the headers pin every struct size.
 * Our own code. */
#include "ages/ages_gplay.h" /* native/systems/gplay/include */
/* The derived asset layouts are added by check_gplay_headers.sh with -include:
 * our own files do not name a derived header (check_unloadable.sh). */
#include <stddef.h>

/* 8-byte fields must sit on 8-byte offsets (ages_abi.h layout rule). */
#define CHECK_ALIGN8(T, f) AGES_STATIC_ASSERT(offsetof(T, f) % 8 == 0, #T "." #f " not 8-aligned")
CHECK_ALIGN8(ages_gplay_value, tags);
CHECK_ALIGN8(ages_gplay_cond_write, value);
CHECK_ALIGN8(ages_gplay_target_desc, ignored);
CHECK_ALIGN8(ages_gplay_target_reply, hits);
CHECK_ALIGN8(ages_gplay_slot_event, payload);
CHECK_ALIGN8(ages_gplay_cmd, payload);

int ages_gplay_headers_check(void);
int ages_gplay_headers_check(void)
{
    ages_gplay_api api;
    return (int)(sizeof(api) / sizeof(void*));
}
