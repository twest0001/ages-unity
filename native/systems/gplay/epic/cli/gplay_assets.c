// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: the cooked layouts of ages/epic/ages_gplay_defs.h (WorldConditions and PropertyBindingUtils
//           enumerations); the asset contents are made up for the scenario.
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

#include <string.h>

#include "ages/epic/ages_gplay_defs.h"
#include "systems/gplay/cli/gplay_assets.h"

static uint32_t write_cond(void* out, uint32_t capacity, const ages_gplay_cond_slot_def* slots, uint32_t slot_count,
                           const ages_gplay_cond_def* conditions, uint32_t condition_count, const char* names)
{
    const uint32_t pool = (uint32_t)strlen(names);
    ages_gplay_cond_header h = {AGES_GPLAY_COND_MAGIC, AGES_GPLAY_ASSET_VERSION, 0, slot_count, condition_count, pool};
    const uint32_t slot_bytes = slot_count * (uint32_t)sizeof *slots;
    const uint32_t cond_bytes = condition_count * (uint32_t)sizeof *conditions;
    h.total_size = (uint32_t)sizeof h + slot_bytes + cond_bytes + ((pool + 3u) & ~3u);
    if (h.total_size > capacity) return 0;
    uint8_t* p = (uint8_t*)out;
    memset(p, 0, h.total_size);
    memcpy(p, &h, sizeof h);
    memcpy(p + sizeof h, slots, slot_bytes);
    memcpy(p + sizeof h + slot_bytes, conditions, cond_bytes);
    memcpy(p + sizeof h + slot_bytes + cond_bytes, names, pool);
    return h.total_size;
}

static ages_gplay_cond_def compare(uint32_t slot, uint32_t compare_op, int32_t x, uint32_t op, uint32_t depth)
{
    ages_gplay_cond_def c;
    memset(&c, 0, sizeof c);
    c.kind = AGES_GPLAY_COND_COMPARE;
    c.op = op;
    c.expression_depth = depth;
    c.slot_a = slot;
    c.compare_op = compare_op;
    memcpy(c.words, &x, 4);
    return c;
}

uint32_t gplay_cli_cond_mixed(void* out, uint32_t capacity)
{
    const ages_gplay_cond_slot_def slots[3] = {
        {AGES_GPLAY_VALUE_I32, AGES_GPLAY_COND_SLOT_PERSISTENT, 0, 5},
        {AGES_GPLAY_VALUE_I32, AGES_GPLAY_COND_SLOT_DYNAMIC, 5, 8},
        {AGES_GPLAY_VALUE_BOOL, AGES_GPLAY_COND_SLOT_DYNAMIC, 13, 5},
    };
    ages_gplay_cond_def c[3];
    c[0] = compare(0, AGES_GPLAY_COMPARE_EQ, 2, AGES_GPLAY_COND_OP_AND, 0);
    c[1] = compare(1, AGES_GPLAY_COMPARE_EQ, 0, AGES_GPLAY_COND_OP_OR, 1);
    memset(&c[2], 0, sizeof c[2]);
    c[2].kind = AGES_GPLAY_COND_HOST;
    c[2].op = AGES_GPLAY_COND_OP_AND;
    c[2].expression_depth = 1;
    c[2].slot_a = 2;
    return write_cond(out, capacity, slots, 3, c, 3, "leveldistanceready");
}

uint32_t gplay_cli_cond_cached(void* out, uint32_t capacity)
{
    const ages_gplay_cond_slot_def slot = {AGES_GPLAY_VALUE_I32, AGES_GPLAY_COND_SLOT_PERSISTENT, 0, 5};
    const ages_gplay_cond_def c = compare(0, AGES_GPLAY_COMPARE_GE, 1, AGES_GPLAY_COND_OP_AND, 0);
    return write_cond(out, capacity, &slot, 1, &c, 1, "level");
}

uint32_t gplay_cli_copy_batch(void* out, uint32_t capacity)
{
    const ages_gplay_bind_copy_def copies[2] = {
        {0, 1, 0, 0, AGES_GPLAY_COPY_FLOAT_TO_INT32, 0},
        {0, 1, 4, 8, AGES_GPLAY_COPY_INT32_TO_DOUBLE, 0},
    };
    ages_gplay_bind_header h = {AGES_GPLAY_BIND_MAGIC, AGES_GPLAY_ASSET_VERSION, 0, 2, 2, 0};
    h.total_size = (uint32_t)(sizeof h + sizeof copies);
    if (h.total_size > capacity) return 0;
    memcpy(out, &h, sizeof h);
    memcpy((uint8_t*)out + sizeof h, copies, sizeof copies);
    return h.total_size;
}

static uint32_t write_preset(void* out, uint32_t capacity, const ages_gplay_target_task_def* tasks, uint32_t count)
{
    ages_gplay_target_header h = {AGES_GPLAY_TARGET_MAGIC, AGES_GPLAY_ASSET_VERSION, 0, count, 0, 0};
    h.total_size = (uint32_t)sizeof h + count * (uint32_t)sizeof *tasks;
    if (h.total_size > capacity) return 0;
    memcpy(out, &h, sizeof h);
    memcpy((uint8_t*)out + sizeof h, tasks, count * sizeof *tasks);
    return h.total_size;
}

uint32_t gplay_cli_preset_area(void* out, uint32_t capacity)
{
    ages_gplay_target_task_def t[2];
    memset(t, 0, sizeof t);
    t[0].type = AGES_GPLAY_TASK_SELECT_AOE;
    t[0].flags = AGES_GPLAY_TASKF_IGNORE_SOURCE;
    t[0].shape = AGES_GPLAY_AOE_SPHERE;
    t[0].radius = 6.0f;
    t[1].type = AGES_GPLAY_TASK_SORT_DISTANCE;
    t[1].flags = AGES_GPLAY_TASKF_ASCENDING;
    return write_preset(out, capacity, t, 2);
}

uint32_t gplay_cli_preset_trace(void* out, uint32_t capacity)
{
    ages_gplay_target_task_def t;
    memset(&t, 0, sizeof t);
    t.type = AGES_GPLAY_TASK_SELECT_TRACE;
    t.flags = AGES_GPLAY_TASKF_IGNORE_SOURCE | AGES_GPLAY_TASKF_MULTI;
    t.shape = AGES_GPLAY_TRACE_LINE;
    t.length = 20.0f;
    return write_preset(out, capacity, &t, 1);
}

static uint32_t write_interaction(void* out, uint32_t capacity, uint32_t flags,
                                  const ages_gplay_interaction_task_def* tasks, uint32_t count)
{
    ages_gplay_interaction_header h;
    memset(&h, 0, sizeof h);
    h.magic = AGES_GPLAY_INTERACTION_MAGIC;
    h.version = AGES_GPLAY_ASSET_VERSION;
    h.total_size = (uint32_t)sizeof h + count * (uint32_t)sizeof(ages_gplay_interaction_task_def);
    h.task_count = count;
    h.flags = flags;
    if (flags == AGES_GPLAY_INTERACTION_HSM) h.hsm_asset_id = 500u;
    else h.behavior_def_id = 600u;
    if (h.total_size > capacity) return 0;
    memcpy(out, &h, sizeof h);
    if (count) memcpy((uint8_t*)out + sizeof h, tasks, count * sizeof *tasks);
    return h.total_size;
}

uint32_t gplay_cli_interaction_machine(void* out, uint32_t capacity)
{
    ages_gplay_interaction_task_def t[2];
    memset(t, 0, sizeof t);
    t[0].task_kind = 1;
    t[0].type = AGES_GPLAY_ITASK_MODIFY_SLOT_TAG;
    t[0].policy = AGES_GPLAY_MODIFY_ON_ENTER_UNDO_ON_EXIT;
    t[0].tag = 42u;
    t[1].task_kind = 2;
    t[1].type = AGES_GPLAY_ITASK_LISTEN_SLOT_EVENT;
    return write_interaction(out, capacity, AGES_GPLAY_INTERACTION_HSM, t, 2);
}

uint32_t gplay_cli_interaction_behavior(void* out, uint32_t capacity)
{
    return write_interaction(out, capacity, AGES_GPLAY_INTERACTION_BEHAVIOR, 0, 0);
}
