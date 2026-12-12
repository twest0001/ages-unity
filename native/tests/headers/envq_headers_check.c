/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile check for the envq contract headers (own + derived) together. */
#include "ages/ages_envq.h"

int ages_envq_headers_check(void);
int ages_envq_headers_check(void)
{
    return (int)(sizeof(ages_envq_api) + sizeof(ages_envq_template_desc) +
                 sizeof(ages_envq_listener_config));
}
