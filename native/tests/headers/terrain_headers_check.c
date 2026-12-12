/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only check of the terrain system's public header. Built by
 * check_terrain_headers.sh as C11 and C++17 with gcc, clang and MinGW under
 * -Wpadded -Werror; the AGES_ASSERT_SIZE lines in the header do the work. */
#include "ages/ages_terrain.h"

int ages_terrain_headers_check(void);
int ages_terrain_headers_check(void) {
    ages_terrain_api api;
    ages_terrain_foliage_type_desc type;
    (void)api;
    (void)type;
    return (int)sizeof(ages_terrain_api);
}
