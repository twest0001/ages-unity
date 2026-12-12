/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* The public wind header compiles as C11 and C++17 (check_wind_headers.sh). */
#include "ages/ages_wind.h"

int ages_wind_headers_check(void);
int ages_wind_headers_check(void)
{
    ages_wind_api api;
    return (int)(sizeof(api) % 8u);
}
