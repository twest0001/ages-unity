/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only check of the crowd system's public header. */
#include "ages/ages_crowd.h"

int ages_crowd_headers_check(void);
int ages_crowd_headers_check(void) {
    ages_crowd_api api;
    (void)api;
    return (int)sizeof(ages_crowd_agent_type);
}
