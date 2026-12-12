/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Compile-only check of the physanim public header (see check_physanim_headers.sh). */
#include "ages/ages_physanim.h"

/* The function table is pointer-sized fields after the 8-byte header. */
AGES_STATIC_ASSERT(sizeof(ages_physanim_api) % 8 == 0, "api table alignment");

int ages_physanim_headers_check(void);
int ages_physanim_headers_check(void)
{
    ages_physanim_api api;
    api.size = (uint32_t)sizeof api;
    api.version = AGES_PHYSANIM_API_MINOR;
    return (int)api.size;
}
