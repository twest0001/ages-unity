/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only check of the manylight public header. Built by
 * check_manylight_headers.sh as C11 and C++17 with gcc, clang and MinGW under
 * -Wpadded -Werror; the AGES_ASSERT_SIZE lines in the header do the work. */
#include "ages/ages_manylight.h"

int ages_manylight_headers_check(void);
int ages_manylight_headers_check(void) {
    ages_manylight_api api;
    ages_manylight_gpu_constants k;
    (void)api;
    (void)k;
    return (int)sizeof(ages_manylight_gpu_constants);
}
