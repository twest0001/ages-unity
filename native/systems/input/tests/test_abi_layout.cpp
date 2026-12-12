// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Field offsets the C# binding and the blob cookers rely on (sizes are asserted
// in the header itself).

#include <stddef.h>
#include <stdio.h>

#include "ages/ages_input.h"

static_assert(offsetof(ages_input_key_event, value) == 8, "key event");
static_assert(offsetof(ages_input_modifier_def, curve_count) == 16, "modifier");
static_assert(offsetof(ages_input_modifier_def, p) == 28, "modifier");
static_assert(offsetof(ages_input_trigger_def, action_id) == 24, "trigger");
static_assert(offsetof(ages_input_action_header, value_type) == 12, "action header");
static_assert(offsetof(ages_input_context_header, query_size) == 36, "context header");
static_assert(offsetof(ages_input_event, value) == 16, "event");
static_assert(offsetof(ages_input_action_state, value) == 16, "action state");

int main()
{
    printf("AGES-PASS input abi layout\n");
    return 0;
}
