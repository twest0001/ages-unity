/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only check of the sslight system's public header. Built by
 * check_sslight_headers.sh as C11 and C++17 with gcc, clang and MinGW under
 * -Wpadded -Werror; the AGES_ASSERT_SIZE lines in the header do the work. */
#include "ages/ages_sslight.h"

int ages_sslight_headers_check(void);
int ages_sslight_headers_check(void) {
    ages_sslight_api api;
    ages_sslight_gpu_constants k;
    (void)api;
    (void)k;
    return (int)sizeof(ages_sslight_gpu_constants);
}
