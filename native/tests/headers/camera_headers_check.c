/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only check of the camera system's public header. Built by
 * check_camera_headers.sh as C11 and C++17 with gcc, clang and MinGW under
 * -Wpadded -Werror; the AGES_ASSERT_SIZE lines in the header do the work. */
#include "ages/ages_camera.h"

int ages_camera_headers_check(void);
int ages_camera_headers_check(void) {
    ages_camera_api api;
    ages_camera_set_desc desc;
    (void)api;
    (void)desc;
    return (int)sizeof(ages_camera_node);
}
