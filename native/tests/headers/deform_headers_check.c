/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only check of the deform system's public header. Built by
 * check_deform_headers.sh as C11 and C++17 with gcc, clang and MinGW under
 * -Wpadded -Werror; the AGES_ASSERT_SIZE lines in the header do the work. */
#include "ages/ages_deform.h"

int ages_deform_headers_check(void);
int ages_deform_headers_check(void) {
    ages_deform_api api;
    (void)api;
    return (int)sizeof(ages_deform_graph_desc);
}
