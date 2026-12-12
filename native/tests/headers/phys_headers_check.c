/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Compile-only check of the phys contract header (see check_phys_headers.sh). */
#include "ages/ages_phys.h"

/* The function table is pointer-sized fields after the 8-byte header. */
AGES_STATIC_ASSERT(sizeof(ages_phys_api) % 8 == 0, "api table alignment");

int ages_phys_headers_check(void);
int ages_phys_headers_check(void)
{
    ages_phys_api api;
    api.size = (uint32_t)sizeof api;
    api.version = AGES_PHYS_API_MINOR;
    return (int)api.size;
}
