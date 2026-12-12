/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only check of the vfx public header and the kernel seam. Built by
 * check_vfx_headers.sh as C11 and C++17 with gcc, clang and MinGW under
 * -Wpadded -Werror; the AGES_ASSERT_SIZE lines in the headers do the work. */
#include "ages/ages_vfx.h"
#include "ages/vfx_kernel.h"
#include "ages/vfx_random.h"

int ages_vfx_headers_check(void);
int ages_vfx_headers_check(void)
{
    ages_vfx_api api;
    ages_vfx_kernel_emitter emitter;
    uint32_t v[4] = {1u, 2u, 3u, 4u};
    ages_vfx_pcg4d(v);
    (void)api;
    (void)emitter;
    return (int)sizeof(ages_vfx_emitter_desc) + (ages_vfx_unorm(v[0]) < 1.0f);
}
