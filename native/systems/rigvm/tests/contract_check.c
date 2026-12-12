/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Compile-only C check of the rigvm contract headers and the layouts they assert. */
#include <stddef.h>

#include "ages/ages_rigvm.h"
#include "ages/ages_rigvm_blob.h"

AGES_STATIC_ASSERT(offsetof(ages_rigvm_item, root_to_world) % 8 == 0, "item transform");
AGES_STATIC_ASSERT(offsetof(ages_rigvm_item, time) % 8 == 0, "item time");
AGES_STATIC_ASSERT(offsetof(ages_rigvm_graph_desc, nodes) % 8 == 0, "graph pointers");

int ages_rigvm_contract_check(void);
int ages_rigvm_contract_check(void)
{
    ages_rigvm_api api;
    api.size = (uint32_t)sizeof api;
    api.version = AGES_RIGVM_API_MINOR;
    return (int)api.size;
}
