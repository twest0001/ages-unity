/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only check of the uiflow public header, built by
 * check_uiflow_headers.sh; the AGES_ASSERT_SIZE lines do the work. */
#include "ages/ages_uiflow.h"

int ages_uiflow_headers_check(void);
int ages_uiflow_headers_check(void) {
    ages_uiflow_api api;
    (void)api;
    return (int)sizeof(ages_uiflow_event);
}
