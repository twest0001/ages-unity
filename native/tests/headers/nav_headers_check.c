/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* The public nav header must compile alone, in every language mode, with no
 * padding warnings and every AGES_ASSERT_SIZE holding. */
#include "ages/ages_nav.h"

int ages_nav_headers_check(void);
int ages_nav_headers_check(void) { return (int)sizeof(ages_nav_api); }
