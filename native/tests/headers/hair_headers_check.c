/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only check of the hair system's public headers. Built by
 * check_hair_headers.sh as C11 and C++17 with gcc, clang and MinGW under
 * -Wpadded -Werror; the AGES_ASSERT_SIZE lines in the headers do the work. */
#include "ages/ages_hair.h"

int ages_hair_headers_check(void);
int ages_hair_headers_check(void) {
    ages_hair_api api;
    ages_hair_frame_input input;
    (void)api;
    (void)input;
    return (int)sizeof(ages_hair_params);
}
