/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Compile-only check of the cloth contract headers (see check_cloth_headers.sh).
 * Includes the derived config header to check its layout; contains no derived code. */
#include "ages/ages_cloth.h"
#include "ages/epic/ages_cloth_config.h"

/* The function table is pointer-sized fields after the 8-byte header. */
AGES_STATIC_ASSERT(sizeof(ages_cloth_api) % 8 == 0, "api table alignment");

int ages_cloth_headers_check(void);
int ages_cloth_headers_check(void)
{
    ages_cloth_api api;
    ages_cloth_config config;
    api.size = (uint32_t)sizeof api;
    api.version = AGES_CLOTH_API_MINOR;
    config.size = (uint32_t)sizeof config;
    config.version = AGES_CLOTH_CONFIG_VERSION;
    return (int)(api.size + config.size);
}
