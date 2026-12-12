/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only check of the sky system's public header. Built by
 * check_sky_headers.sh as C11 and C++17 with gcc, clang and MinGW under
 * -Wpadded -Werror; the AGES_ASSERT_SIZE lines in the header do the work. */
#include "ages/ages_sky.h"

int ages_sky_headers_check(void);
int ages_sky_headers_check(void) {
    ages_sky_api api;
    ages_sky_gpu_constants k;
    (void)api;
    (void)k;
    return (int)sizeof(ages_sky_gpu_constants);
}
