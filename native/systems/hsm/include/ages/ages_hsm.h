/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_hsm.h - hierarchical state machines with behaviour-tree-style child
 * selection. Tasks are run by the host: the library writes enter/exit commands
 * and the host reports task results. Public C API of the "hsm" system library.
 *
 * Every time a task is entered it gets an activation number, given in its
 * TASK_ENTER command. The host sends that number back with the result, and a
 * result for an earlier activation is dropped, so a late result never lands on
 * a state that was exited and entered again.
 *
 * Engine-neutral. Time is in seconds.
 *
 * Threading (docs/ARCHITECTURE.md section 4):
 *   MAIN  never concurrent with any other call into this system;
 *   READ  concurrent with other READ and RANGE calls;
 *   RANGE job-safe over a disjoint index range.
 *
 * Every table function takes the plugin context first and returns ages_result.
 * Batch input functions apply every valid entry, skip the others, and return
 * the first error.
 */
#ifndef AGES_HSM_H
#define AGES_HSM_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_HSM_API_MAJOR 2u
#define AGES_HSM_API_MINOR 0u
#define AGES_HSM_STATE_SCHEMA 2u

/* Limits (also answered by desc->query). */
#define AGES_HSM_MAX_DEPTH 8u                 /* states on an active path, root included */
#define AGES_HSM_MAX_ACTIVE_TASKS 8u          /* tasks on any root-to-leaf path */
#define AGES_HSM_MAX_TRANSITIONS_PER_TICK 4u
#define AGES_HSM_MAX_CMDS_PER_TICK 128u       /* per instance; size tick_range's view with this */
#define AGES_HSM_MAX_EVENTS 8u                /* queued events per instance */
#define AGES_HSM_MAX_STATES 65535u
#define AGES_HSM_MAX_TRANSITIONS 65535u
#define AGES_HSM_MAX_TASKS 65535u
#define AGES_HSM_MAX_CONDITIONS 65535u
#define AGES_HSM_MAX_PARAMS 256u              /* 32-bit words per instance */
#define AGES_HSM_MAX_INSTANCES 1048576u
#define AGES_HSM_MAX_RANDOM_CHILDREN 64u      /* children of a RANDOM_CHILDREN state */

#define AGES_HSM_NONE 0xFFFFFFFFu             /* "no state" / "no task" index */

AGES_DEFINE_HANDLE(ages_hsm_instance);

/* ---- asset blob ----------------------------------------------------------- *
 * Little-endian, 4-byte aligned. In order, with no gaps:
 *   ages_hsm_asset_header,
 *   ages_hsm_state_def[state_count],
 *   ages_hsm_transition_def[transition_count],
 *   ages_hsm_task_def[task_count],
 *   ages_hsm_condition_def[condition_count],
 *   ages_hsm_param_def[param_count].
 * total_size is exactly that sum. asset_register validates every field.
 *
 * Tree rules: state 0 is the root (parent AGES_HSM_NONE). Every other state's
 * parent has a smaller index and lists it in its [child_begin, child_begin +
 * child_count) range; sibling order is selection priority.
 */
#define AGES_HSM_ASSET_MAGIC AGES_FOURCC('A', 'H', 'S', 'M')
#define AGES_HSM_ASSET_VERSION 1u

typedef struct ages_hsm_asset_header {
    uint32_t magic;       /* AGES_HSM_ASSET_MAGIC */
    uint32_t version;     /* AGES_HSM_ASSET_VERSION */
    uint32_t header_size; /* sizeof(ages_hsm_asset_header) */
    uint32_t total_size;  /* bytes of the whole blob */
    uint32_t state_count; /* >= 1 */
    uint32_t transition_count;
    uint32_t task_count;
    uint32_t condition_count;
    uint32_t param_count;
    uint32_t flags;       /* 0 */
} ages_hsm_asset_header;
AGES_ASSERT_SIZE(ages_hsm_asset_header, 40);

/* State flags. */
#define AGES_HSM_STATE_RANDOM_CHILDREN 1u /* try children in a random order (instance PRNG) */
#define AGES_HSM_STATE_COMPLETE_ALL    2u /* succeeds when all its tasks succeed (default: any) */

typedef struct ages_hsm_state_def {
    uint32_t id;     /* ages_name_id of the state name (debugging) */
    uint32_t flags;  /* AGES_HSM_STATE_* */
    uint32_t parent; /* state index, AGES_HSM_NONE for the root */
    uint32_t child_begin, child_count;
    uint32_t transition_begin, transition_count;
    uint32_t task_begin, task_count;
    uint32_t enter_cond_begin, enter_cond_count; /* all must pass */
    uint32_t _pad0;
} ages_hsm_state_def;
AGES_ASSERT_SIZE(ages_hsm_state_def, 48);

#define AGES_HSM_TRIGGER_EVENT           1 /* a queued event with event_id */
#define AGES_HSM_TRIGGER_TASKS_SUCCEEDED 2 /* the state completed successfully */
#define AGES_HSM_TRIGGER_TASKS_FAILED    3 /* the state completed with a failure */
#define AGES_HSM_TRIGGER_CONDITION       4 /* evaluated every tick */
#define AGES_HSM_TRIGGER_TIMEOUT         5 /* time in the state >= seconds */

/* Special targets (not state indices). The instance stops with that status. */
#define AGES_HSM_TARGET_SUCCEEDED 0xFFFFFFFEu
#define AGES_HSM_TARGET_FAILED    0xFFFFFFFDu

/* One tick of an instance. The first tick only enters the initial state. Later
 * one transition is chosen from these candidates, looked at in this order:
 *  1. EVENT, CONDITION and TIMEOUT transitions of the active states, leaf to
 *     root, in asset order;
 *  2. if a state completed, the TASKS_SUCCEEDED / TASKS_FAILED transitions from
 *     the topmost completed state up to the root, in asset order.
 * A candidate replaces an earlier one only with a strictly higher priority, so
 * at equal priority a candidate of group 1 beats one of group 2. A target that
 * cannot be selected (enter conditions) is skipped. If a state completed and
 * there is no candidate at all, the machine restarts from the root.
 * Entering: the states above the target stay active; the target and everything
 * below it are (re-)entered. A path with no task on any state completes at once,
 * so such states chain within a tick, up to AGES_HSM_MAX_TRANSITIONS_PER_TICK. */
typedef struct ages_hsm_transition_def {
    int32_t trigger;       /* AGES_HSM_TRIGGER_* */
    uint32_t event_id;     /* EVENT only */
    uint32_t cond_begin, cond_count; /* all must pass, with any trigger */
    uint32_t target;       /* state index or AGES_HSM_TARGET_* */
    int32_t priority;
    float seconds;         /* TIMEOUT only */
    uint32_t _pad0;
} ages_hsm_transition_def;
AGES_ASSERT_SIZE(ages_hsm_transition_def, 32);

typedef struct ages_hsm_task_def {
    uint32_t kind;         /* host-defined task kind id */
    uint32_t param_offset; /* word offset into the instance parameters */
    uint32_t param_count;
    uint32_t flags;        /* 0 */
} ages_hsm_task_def;
AGES_ASSERT_SIZE(ages_hsm_task_def, 16);

#define AGES_HSM_OP_LT 1
#define AGES_HSM_OP_LE 2
#define AGES_HSM_OP_EQ 3
#define AGES_HSM_OP_NE 4
#define AGES_HSM_OP_GE 5
#define AGES_HSM_OP_GT 6
#define AGES_HSM_TYPE_F32 1
#define AGES_HSM_TYPE_I32 2

typedef struct ages_hsm_condition_def {
    uint32_t param;         /* parameter word index */
    int32_t op;             /* AGES_HSM_OP_*: params[param] op constant */
    int32_t type;           /* AGES_HSM_TYPE_* */
    uint32_t constant_bits; /* float or int32 bit pattern */
} ages_hsm_condition_def;
AGES_ASSERT_SIZE(ages_hsm_condition_def, 16);

typedef struct ages_hsm_param_def {
    int32_t type;          /* AGES_HSM_TYPE_* */
    uint32_t default_bits;
} ages_hsm_param_def;
AGES_ASSERT_SIZE(ages_hsm_param_def, 8);

/* ---- inputs --------------------------------------------------------------- */
typedef struct ages_hsm_param_write {
    ages_hsm_instance inst;
    uint32_t index;
    uint32_t bits;
} ages_hsm_param_write;
AGES_ASSERT_SIZE(ages_hsm_param_write, 16);

typedef struct ages_hsm_event_in {
    ages_hsm_instance inst;
    uint32_t event_id;
    uint32_t _pad0;
    uint64_t payload;
} ages_hsm_event_in;
AGES_ASSERT_SIZE(ages_hsm_event_in, 24);

#define AGES_HSM_TASK_RUNNING   0
#define AGES_HSM_TASK_SUCCEEDED 1
#define AGES_HSM_TASK_FAILED    2

typedef struct ages_hsm_task_result {
    ages_hsm_instance inst;
    uint32_t task_index; /* as given in the TASK_ENTER command */
    int32_t status;      /* AGES_HSM_TASK_* */
    uint32_t activation; /* as given in the TASK_ENTER command */
    uint32_t _pad0;
} ages_hsm_task_result;
AGES_ASSERT_SIZE(ages_hsm_task_result, 24);

/* ---- outputs -------------------------------------------------------------- */
#define AGES_HSM_CMD_STATE_ENTER 1
#define AGES_HSM_CMD_STATE_EXIT  2
#define AGES_HSM_CMD_TASK_ENTER  3
#define AGES_HSM_CMD_TASK_EXIT   4

/* Order within one transition: exits leaf-first (a state's tasks in reverse,
 * then the state), then enters root-first (the state, then its tasks). */
typedef struct ages_hsm_cmd {
    ages_hsm_instance inst;
    int32_t kind;          /* AGES_HSM_CMD_* */
    uint32_t state;        /* state index */
    uint32_t task_index;   /* AGES_HSM_NONE for state commands */
    uint32_t task_kind;
    uint32_t param_offset; /* the task's block in the instance parameters */
    uint32_t param_count;
    uint32_t activation;   /* task commands: which entry of the task this is (never 0,
                              unique within the instance); 0 for state commands */
    uint32_t _pad0;
} ages_hsm_cmd;
AGES_ASSERT_SIZE(ages_hsm_cmd, 40);

#define AGES_HSM_STATUS_RUNNING   0 /* includes not yet ticked: path_len is 0 */
#define AGES_HSM_STATUS_SUCCEEDED 1
#define AGES_HSM_STATUS_FAILED    2

/* The caller sets size and version before instance_info. */
typedef struct ages_hsm_instance_info {
    uint32_t size; uint32_t version; /* AGES_HSM_INSTANCE_INFO_VERSION */
    uint64_t asset_id;
    uint64_t user;
    uint64_t last_event_payload;     /* payload of the last event that caused a transition */
    uint32_t last_event_id;
    int32_t status;                  /* AGES_HSM_STATUS_* */
    float time_in_state;             /* seconds since the active leaf was entered */
    uint32_t path_len;
    uint32_t path[8];                /* state indices, root first */
} ages_hsm_instance_info;
#define AGES_HSM_INSTANCE_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_hsm_instance_info, 80);

typedef struct ages_hsm_api {
    uint32_t size; uint32_t version; /* sizeof(ages_hsm_api), AGES_HSM_API_MINOR */

    /* MAIN: the blob is validated and copied (blob.data, blob.count bytes,
     * stride 1). Assets are not part of the state blob; the host re-registers
     * them before state_load. Replacing an id with different bytes restarts its
     * live instances from the root on their next tick, with no exit commands;
     * their parameters are kept if the parameter types are unchanged. */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, uint64_t asset_id, ages_cview blob);
    /* MAIN: AGES_ERR_STATE while an instance uses the asset. */
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, uint64_t asset_id);
    /* MAIN: the instance enters its first state on its next tick. */
    ages_result (AGES_CALL *instance_create)(ages_plugin_ctx* ctx, uint64_t asset_id, uint64_t user,
                                             ages_hsm_instance* out_instance);
    /* MAIN: emits no commands; the host stops the instance's tasks itself. */
    ages_result (AGES_CALL *instance_destroy)(ages_plugin_ctx* ctx, ages_hsm_instance instance);

    /* MAIN: take effect on the instance's next tick. */
    ages_result (AGES_CALL *params_write)(ages_plugin_ctx* ctx, const ages_hsm_param_write* writes, uint32_t count);
    /* READ */
    ages_result (AGES_CALL *params_read)(ages_plugin_ctx* ctx, ages_hsm_instance instance, uint32_t first,
                                         uint32_t count, uint32_t* out_bits);
    /* MAIN: events live until the instance's next transition evaluation. A full queue
     * (AGES_HSM_MAX_EVENTS) gives AGES_ERR_BUFFER_TOO_SMALL for that entry. */
    ages_result (AGES_CALL *events_post)(ages_plugin_ctx* ctx, const ages_hsm_event_in* events, uint32_t count);
    /* MAIN: a result is ignored (AGES_OK) unless its task is active and
     * activation is that of its current entry. Activation numbers are part of the
     * saved state, so loading an older state reuses them: discard results that
     * are still in flight when you do. */
    ages_result (AGES_CALL *task_results)(ages_plugin_ctx* ctx, const ages_hsm_task_result* results, uint32_t count);

    /* READ */
    ages_result (AGES_CALL *instance_count)(ages_plugin_ctx* ctx, uint32_t* out_count);
    /* RANGE: ticks instances [begin, end) of the dense order (creation slot
     * order). Writes their commands, packed and in instance order, to the start
     * of `commands` (ages_hsm_cmd) and the number to *out_count.
     * The view struct is only read during the call. commands->count >= (end - begin) * AGES_HSM_MAX_CMDS_PER_TICK. Concatenating
     * the output of consecutive ranges equals one call over their union. */
    ages_result (AGES_CALL *tick_range)(ages_plugin_ctx* ctx, float dt, uint32_t begin, uint32_t end,
                                        const ages_view* commands, uint32_t* out_count);
    /* READ */
    ages_result (AGES_CALL *instance_info)(ages_plugin_ctx* ctx, ages_hsm_instance instance,
                                           ages_hsm_instance_info* out_info);
} ages_hsm_api;
AGES_ASSERT_SIZE(ages_hsm_api, 8 + 11 * 8);

AGES_END_C

#endif /* AGES_HSM_H */
