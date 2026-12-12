/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only check of the animgraph system's public header. Built by
 * check_animgraph_headers.sh as C11 and C++17 with gcc, clang and MinGW under
 * -Wpadded -Werror; the AGES_ASSERT_SIZE lines in the header do the work. */
#include "ages/ages_animgraph.h"

int ages_animgraph_headers_check(void);
int ages_animgraph_headers_check(void) {
    ages_animgraph_api api;
    ages_animgraph_frame frame;
    (void)api;
    (void)frame;
    return (int)sizeof(ages_animgraph_frame);
}
