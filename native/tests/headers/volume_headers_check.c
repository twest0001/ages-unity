/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only check of the volume system's public header. Built by
 * check_volume_headers.sh as C11 and C++17 with gcc, clang and MinGW under
 * -Wpadded -Werror; the AGES_ASSERT_SIZE lines in the header do the work. */
#include "ages/ages_volume.h"

int ages_volume_headers_check(void);
int ages_volume_headers_check(void) {
    ages_volume_api api;
    ages_volume_gpu_instance instance;
    (void)api;
    (void)instance;
    return (int)sizeof(ages_volume_gpu_view);
}
