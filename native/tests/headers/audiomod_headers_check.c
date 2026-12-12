/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only check of the audiomod public header. Built by
 * check_audiomod_headers.sh as C11 and C++17 with gcc, clang and MinGW under
 * -Wpadded -Werror; the AGES_ASSERT_SIZE lines in the header do the work. */
#include "ages/ages_audiomod.h"

int ages_audiomod_headers_check(void);
int ages_audiomod_headers_check(void) {
    ages_am_api api;
    ages_am_bank_desc bank;
    (void)api;
    (void)bank;
    return (int)sizeof(ages_am_command);
}
