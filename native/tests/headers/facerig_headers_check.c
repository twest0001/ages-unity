/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only check of the face rig system's public header. Built by
 * check_facerig_headers.sh as C11 and C++17 with gcc, clang and MinGW under
 * -Wpadded -Werror; the AGES_ASSERT_SIZE lines in the header do the work. */
#include "ages/ages_facerig.h"

int ages_facerig_headers_check(void);
int ages_facerig_headers_check(void) {
    ages_facerig_api api;
    ages_facerig_rig_desc desc;
    (void)api;
    (void)desc;
    return (int)sizeof(ages_facerig_rig_info);
}
