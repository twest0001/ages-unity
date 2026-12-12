/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile check of the sdf public header (check_sdf_headers.sh). */
#include "ages/ages_sdf.h"
#include "ages/ages_sdf.h"

int ages_sdf_headers_check(void);
int ages_sdf_headers_check(void) { return (int)sizeof(ages_sdf_api); }
