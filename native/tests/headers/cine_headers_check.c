/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Compile check of the public cine header (check_cine_headers.sh). */
#include "ages/ages_cine.h"

int ages_cine_headers_check(void);
int ages_cine_headers_check(void) { return (int)sizeof(ages_cine_api); }
