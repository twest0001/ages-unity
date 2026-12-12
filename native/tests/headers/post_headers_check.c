/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only check of the post system's public header. Built by
 * check_post_headers.sh as C11 and C++17 with gcc, clang and MinGW under
 * -Wpadded -Werror; the AGES_ASSERT_SIZE lines in the header do the work. */
#include "ages/ages_post.h"

int ages_post_headers_check(void);
int ages_post_headers_check(void) {
    ages_post_api api;
    ages_post_gpu_constants k;
    (void)api;
    (void)k;
    return (int)sizeof(ages_post_gpu_constants);
}
