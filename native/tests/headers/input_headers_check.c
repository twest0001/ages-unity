/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* input_headers_check.c - compile check for the input contract header. Built as
 * C11 and as C++17 (gcc, clang, MinGW) with -Wall -Wextra -Wpedantic -Wpadded
 * -Werror: any implicit padding or size drift fails the build. */
#include "ages/ages_input.h" /* native/systems/input/include */

int ages_input_headers_check(void);
int ages_input_headers_check(void) { return (int)sizeof(ages_input_api); }
