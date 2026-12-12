/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
#include "ages/ages_ephem.h"
int ages_ephem_headers_check(void);
int ages_ephem_headers_check(void) { return (int)sizeof(ages_ephem_api) > 0 ? 0 : 1; }
