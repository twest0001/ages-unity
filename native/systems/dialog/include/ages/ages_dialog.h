/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_dialog.h - branching conversations: lines, player choices, requirements,
 * side effects, linked sub-conversations and "go back". Public C API of the
 * "dialog" system library. Design: docs/systems/dialog/DESIGN.md.
 *
 * The library walks a conversation graph and stops whenever the host has to act:
 * show a line and wait for a choice, or run an action / side effect and report
 * back. It never calls into the host. Conditions are evaluated against a block of
 * variables each instance owns; the host keeps them current.
 *
 * The library holds no text. Lines, choices and speakers are 32-bit ids and
 * indices that the host maps to its own localised strings and actors.
 *
 * Engine-neutral.
 *
 * Threading (docs/ARCHITECTURE.md section 4):
 *   MAIN  never concurrent with any other call into this system;
 *   READ  concurrent with other READ calls.
 *
 * Every table function takes the plugin context first and returns ages_result.
 */
#ifndef AGES_DIALOG_H
#define AGES_DIALOG_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_DIALOG_API_MAJOR 1u
#define AGES_DIALOG_API_MINOR 0u
#define AGES_DIALOG_STATE_SCHEMA 1u

/* Limits (also answered by desc->query). */
#define AGES_DIALOG_MAX_ASSETS 4096u
#define AGES_DIALOG_MAX_INSTANCES 65536u
#define AGES_DIALOG_MAX_NODES 65535u         /* per asset; links, requirements, effects, choice defs too */
#define AGES_DIALOG_MAX_ENTRIES 4096u        /* per asset */
#define AGES_DIALOG_MAX_VARS 256u            /* per asset and per instance */
#define AGES_DIALOG_MAX_NODE_EFFECTS 16u
#define AGES_DIALOG_MAX_CHOICES 64u          /* branches of one node, silent ones included;
                                                a choices_read buffer needs one more */
#define AGES_DIALOG_MAX_REPEAT 32u           /* entries one repeating choice def can produce */
#define AGES_DIALOG_MAX_LINK_DEPTH 8u        /* links followed while collecting choices */
#define AGES_DIALOG_MAX_SCOPE 8u             /* nested linked sub-conversations */
#define AGES_DIALOG_MAX_CHECKPOINTS 32u      /* oldest dropped */
#define AGES_DIALOG_MAX_STEPS 64u            /* nodes entered by one call before END_LOOP */
#define AGES_DIALOG_MAX_CMDS 128u            /* commands one call can write; size the view with this */

#define AGES_DIALOG_NONE 0xFFFFFFFFu         /* "no variable" / "no choice def" */

AGES_DEFINE_HANDLE(ages_dialog_instance);

/* ---- asset blob ----------------------------------------------------------- *
 * Little-endian, 4-byte aligned. In order, with no gaps:
 *   ages_dialog_asset_header,
 *   ages_dialog_node_def[node_count],       ids nonzero, strictly ascending
 *   uint32_t[link_count],                   node indices into the array above
 *   ages_dialog_requirement_def[requirement_count],
 *   ages_dialog_effect_def[effect_count],
 *   ages_dialog_choice_def[choice_count],
 *   ages_dialog_var_def[var_count],         name ids unique
 *   ages_dialog_entry_def[entry_count].     (entry_id, identifier_id) unique
 * total_size is exactly that sum. asset_register validates every field: ranges,
 * indices, enum values, unused fields zero.
 *
 * The order of a node's links, and of an entry's links, is the designer's
 * left-to-right order (it matters for AGES_DIALOG_ORDER_FIRST / _LAST).
 */
#define AGES_DIALOG_ASSET_MAGIC AGES_FOURCC('A', 'D', 'L', 'G')
#define AGES_DIALOG_ASSET_VERSION 1u

typedef struct ages_dialog_asset_header {
    uint32_t magic;       /* AGES_DIALOG_ASSET_MAGIC */
    uint32_t version;     /* AGES_DIALOG_ASSET_VERSION */
    uint32_t header_size; /* sizeof(ages_dialog_asset_header) */
    uint32_t total_size;  /* bytes of the whole blob */
    uint32_t node_count;  /* >= 1 */
    uint32_t link_count;
    uint32_t requirement_count;
    uint32_t effect_count;
    uint32_t choice_count;
    uint32_t var_count;
    uint32_t entry_count;
    uint32_t flags;       /* 0 */
} ages_dialog_asset_header;
AGES_ASSERT_SIZE(ages_dialog_asset_header, 48);

/* Node kinds. */
#define AGES_DIALOG_NODE_LINE           1 /* show a line, wait for a choice */
#define AGES_DIALOG_NODE_ACTION         2 /* the host runs it and says what happens next */
#define AGES_DIALOG_NODE_PASS           3 /* advance at once */
#define AGES_DIALOG_NODE_LINK           4 /* run the entry point link_entry_id, then continue here */
#define AGES_DIALOG_NODE_RETURN_LAST    5 /* back to the choice before the last one */
#define AGES_DIALOG_NODE_RETURN_CURRENT 6 /* offer the last choice again */
#define AGES_DIALOG_NODE_RETURN_START   7 /* start over */
#define AGES_DIALOG_NODE_END            8 /* end the conversation; takes no effects */

#define AGES_DIALOG_NODE_IGNORE_REQUIREMENTS_ON_ADVANCE 1u /* requirements only gate the offer */

/* Which destination is taken when advancing without the player choosing one. It
 * is read from the node being left. */
#define AGES_DIALOG_ORDER_RANDOM 0
#define AGES_DIALOG_ORDER_FIRST  1
#define AGES_DIALOG_ORDER_LAST   2

typedef struct ages_dialog_node_def {
    uint32_t id;          /* stable node id, nonzero; live state refers to nodes by it */
    int32_t kind;         /* AGES_DIALOG_NODE_* */
    uint32_t flags;       /* AGES_DIALOG_NODE_* flags */
    int32_t branch_order; /* AGES_DIALOG_ORDER_* */
    uint32_t link_begin, link_count;               /* destinations */
    uint32_t requirement_begin, requirement_count; /* to enter this node */
    uint32_t effect_begin, effect_count;           /* when it runs; count <= MAX_NODE_EFFECTS */
    uint32_t choice_begin, choice_count;           /* the player choices that lead here */
    uint32_t speaker_id;    /* participant name id (LINE) */
    uint32_t text_id;       /* host text key (LINE) */
    uint32_t task_kind;     /* host-defined (ACTION) */
    uint32_t link_entry_id; /* entry point name id (LINK) */
    uint32_t user_data;     /* passed back in this node's commands */
    uint32_t _pad0;
} ages_dialog_node_def;
AGES_ASSERT_SIZE(ages_dialog_node_def, 72);

#define AGES_DIALOG_OP_LT 1
#define AGES_DIALOG_OP_LE 2
#define AGES_DIALOG_OP_EQ 3
#define AGES_DIALOG_OP_NE 4
#define AGES_DIALOG_OP_GE 5
#define AGES_DIALOG_OP_GT 6
#define AGES_DIALOG_TYPE_F32 1
#define AGES_DIALOG_TYPE_I32 2

/* Ordered: a node's result is the highest result of its requirements. */
#define AGES_DIALOG_REQ_PASSED         0
#define AGES_DIALOG_REQ_FAILED_VISIBLE 1 /* choices are listed as unavailable */
#define AGES_DIALOG_REQ_FAILED_HIDDEN  2 /* not listed at all */

typedef struct ages_dialog_requirement_def {
    uint32_t var;           /* variable index: vars[var] op constant */
    int32_t op;             /* AGES_DIALOG_OP_* */
    uint32_t constant_bits; /* float or int32 bit pattern, per the variable's type */
    int32_t on_fail;        /* AGES_DIALOG_REQ_FAILED_* */
} ages_dialog_requirement_def;
AGES_ASSERT_SIZE(ages_dialog_requirement_def, 16);

#define AGES_DIALOG_EFFECT_SET  1 /* vars[target] = value */
#define AGES_DIALOG_EFFECT_ADD  2 /* vars[target] += value (I32 wraps) */
#define AGES_DIALOG_EFFECT_HOST 3 /* an EFFECT command; the node waits for complete */

typedef struct ages_dialog_effect_def {
    int32_t kind;    /* AGES_DIALOG_EFFECT_* */
    uint32_t target; /* SET/ADD: variable index; HOST: host-defined effect kind */
    uint32_t bits;   /* SET/ADD: value bit pattern; HOST: data for the host */
    uint32_t _pad0;
} ages_dialog_effect_def;
AGES_ASSERT_SIZE(ages_dialog_effect_def, 16);

typedef struct ages_dialog_choice_def {
    uint32_t text_id;    /* host text key */
    uint32_t tag_id;     /* host-defined tag name id, 0 = none */
    uint32_t repeat_var; /* AGES_DIALOG_NONE: one entry. Else an I32 variable giving the
                            number of entries (clamped to 0..MAX_REPEAT), param = 0.. */
    uint32_t user_data;
} ages_dialog_choice_def;
AGES_ASSERT_SIZE(ages_dialog_choice_def, 16);

typedef struct ages_dialog_var_def {
    uint32_t name_id;
    int32_t type;          /* AGES_DIALOG_TYPE_* */
    uint32_t default_bits;
} ages_dialog_var_def;
AGES_ASSERT_SIZE(ages_dialog_var_def, 12);

typedef struct ages_dialog_entry_def {
    uint32_t entry_id;      /* name id of the entry point */
    uint32_t identifier_id; /* tells several same-named entries apart, 0 = default */
    uint32_t link_begin, link_count; /* first nodes, in the link table */
} ages_dialog_entry_def;
AGES_ASSERT_SIZE(ages_dialog_entry_def, 16);

/* ---- inputs --------------------------------------------------------------- */
typedef struct ages_dialog_var_write {
    ages_dialog_instance inst;
    uint32_t index; /* variable index of the instance's start asset */
    uint32_t bits;
} ages_dialog_var_write;
AGES_ASSERT_SIZE(ages_dialog_var_write, 16);

/* The host's answer to a node it was asked to run (EXEC and/or EFFECT). A node
 * that only had host effects gets the result its kind implies: pass type 0. */
#define AGES_DIALOG_RESULT_DEFAULT        0 /* what the node's kind does (ACTION: ADVANCE) */
#define AGES_DIALOG_RESULT_ADVANCE        1
#define AGES_DIALOG_RESULT_ADVANCE_TO     2 /* go to node_id (same asset), no requirement check */
#define AGES_DIALOG_RESULT_PAUSE          3 /* show a line and wait for a choice */
#define AGES_DIALOG_RESULT_RETURN_LAST    4
#define AGES_DIALOG_RESULT_RETURN_CURRENT 5
#define AGES_DIALOG_RESULT_RETURN_START   6
#define AGES_DIALOG_RESULT_ABORT          7 /* ends the conversation; effects are skipped */

typedef struct ages_dialog_result {
    int32_t type;        /* AGES_DIALOG_RESULT_*; other values only for ACTION nodes */
    uint32_t node_id;    /* ADVANCE_TO */
    uint32_t speaker_id; /* PAUSE: 0 = the node's */
    uint32_t text_id;    /* PAUSE: 0 = the node's */
} ages_dialog_result;
AGES_ASSERT_SIZE(ages_dialog_result, 16);

/* ---- outputs -------------------------------------------------------------- */
#define AGES_DIALOG_CMD_NODE_ENTER 1 /* every node, in the order entered */
#define AGES_DIALOG_CMD_EXEC       2 /* run an ACTION node, then call complete(serial) */
#define AGES_DIALOG_CMD_EFFECT     3 /* run a host effect, then call complete(serial) */
#define AGES_DIALOG_CMD_LINE       4 /* show a line */
#define AGES_DIALOG_CMD_CHOICES    5 /* waiting for choose(serial); read choices_read */
#define AGES_DIALOG_CMD_ENDED      6 /* end_reason */

/* A node that waits for the host writes EXEC (ACTION only) before its EFFECTs and
 * one complete answers all of them. If the answer is ABORT, the host must not
 * have run the effects. */
typedef struct ages_dialog_cmd {
    ages_dialog_instance inst;
    uint64_t asset_id;  /* asset of node_id */
    int32_t kind;       /* AGES_DIALOG_CMD_* */
    uint32_t node_id;   /* 0 for ENDED without a node */
    uint32_t serial;    /* for complete / choose */
    uint32_t speaker_id;
    uint32_t text_id;
    uint32_t task_kind; /* EXEC: the node's; EFFECT: the effect kind */
    uint32_t data;      /* EXEC, NODE_ENTER, LINE: node user_data; EFFECT: effect bits */
    uint32_t param;     /* repeat index of the choice that led here */
    int32_t end_reason; /* ENDED: AGES_DIALOG_END_* */
    uint32_t _pad0;
} ages_dialog_cmd;
AGES_ASSERT_SIZE(ages_dialog_cmd, 56);

/* The implicit "continue" choice (no node). It is the last entry, present only
 * when no other choice is available. */
#define AGES_DIALOG_CHOICE_CONTINUE 1u

typedef struct ages_dialog_choice {
    uint64_t asset_id;   /* destination asset (0 for CONTINUE) */
    uint32_t node_id;    /* destination node (0 for CONTINUE) */
    uint32_t choice_def; /* index in that asset's choice table, AGES_DIALOG_NONE for CONTINUE */
    uint32_t text_id;    /* 0 for CONTINUE: the host supplies the wording */
    uint32_t tag_id;
    uint32_t user_data;
    uint32_t param;      /* repeat index */
    int32_t available;   /* 0: listed but cannot be picked */
    uint32_t flags;      /* AGES_DIALOG_CHOICE_* */
} ages_dialog_choice;
AGES_ASSERT_SIZE(ages_dialog_choice, 40);

#define AGES_DIALOG_STATUS_IDLE           0 /* created, not started */
#define AGES_DIALOG_STATUS_WAITING_CHOICE 1
#define AGES_DIALOG_STATUS_WAITING_HOST   2
#define AGES_DIALOG_STATUS_ENDED          3

#define AGES_DIALOG_END_NONE     0
#define AGES_DIALOG_END_COMPLETE 1 /* nowhere left to go */
#define AGES_DIALOG_END_ABORTED  2 /* END node, ABORT result or abort() */
#define AGES_DIALOG_END_NO_ENTRY 3 /* unknown entry, or all its destinations hidden */
#define AGES_DIALOG_END_LOOP     4 /* MAX_STEPS nodes without waiting */
#define AGES_DIALOG_END_ASSET    5 /* a node or asset in use disappeared */

/* The caller sets size and version before instance_info. */
typedef struct ages_dialog_instance_info {
    uint32_t size; uint32_t version; /* AGES_DIALOG_INSTANCE_INFO_VERSION */
    uint64_t asset_id;               /* start asset (owns the variables) */
    uint64_t user;
    uint64_t node_asset_id;
    uint32_t node_id;                /* current node, 0 if none */
    int32_t status;                  /* AGES_DIALOG_STATUS_* */
    int32_t end_reason;              /* AGES_DIALOG_END_* */
    uint32_t serial;
    uint32_t choice_count;           /* what choices_read would return */
    uint32_t var_count;
    uint32_t scope_depth;
    uint32_t checkpoint_count;
} ages_dialog_instance_info;
#define AGES_DIALOG_INSTANCE_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_dialog_instance_info, 64);

/* Calls that write commands (start, choose, complete, refresh, abort) take a view
 * of ages_dialog_cmd with count >= AGES_DIALOG_MAX_CMDS (else
 * AGES_ERR_BUFFER_TOO_SMALL and nothing happens) and set *out_count. Handle all
 * of them before calling the library again for the same instance. */
typedef struct ages_dialog_api {
    uint32_t size; uint32_t version; /* sizeof(ages_dialog_api), AGES_DIALOG_API_MINOR */

    /* MAIN: the blob is validated and copied (blob.data, blob.count bytes, stride
     * 1). Assets are not part of the state blob; the host re-registers them before
     * state_load. Replacing an id keeps live instances: their nodes are found
     * again by node id and their variables by name. */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, uint64_t asset_id, ages_cview blob);
    /* MAIN: AGES_ERR_STATE while a waiting instance started from it or is on one
     * of its nodes. */
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, uint64_t asset_id);
    /* MAIN: IDLE, with the asset's variable defaults. `seed` drives random branch
     * order; `user` is returned by instance_info. */
    ages_result (AGES_CALL *instance_create)(ages_plugin_ctx* ctx, uint64_t asset_id, uint64_t user,
                                             uint64_t seed, ages_dialog_instance* out_instance);
    /* MAIN: writes no commands. */
    ages_result (AGES_CALL *instance_destroy)(ages_plugin_ctx* ctx, ages_dialog_instance instance);

    /* MAIN: applies every valid write and returns the first error. */
    ages_result (AGES_CALL *vars_write)(ages_plugin_ctx* ctx, const ages_dialog_var_write* writes, uint32_t count);
    /* READ */
    ages_result (AGES_CALL *vars_read)(ages_plugin_ctx* ctx, ages_dialog_instance instance, uint32_t first,
                                       uint32_t count, uint32_t* out_bits);

    /* MAIN: from IDLE or ENDED (variables are kept); AGES_ERR_STATE while waiting.
     * Entry points are looked up in the start asset only. A missing entry is not
     * an error: ENDED with END_NO_ENTRY. */
    ages_result (AGES_CALL *start)(ages_plugin_ctx* ctx, ages_dialog_instance instance, uint32_t entry_id,
                                   uint32_t identifier_id, const ages_view* commands, uint32_t* out_count);
    /* MAIN: picks choices_read()[choice_index]. AGES_ERR_STATE unless waiting for
     * a choice with this serial, or for an unavailable choice. */
    ages_result (AGES_CALL *choose)(ages_plugin_ctx* ctx, ages_dialog_instance instance, uint32_t serial,
                                    uint32_t choice_index, const ages_view* commands, uint32_t* out_count);
    /* MAIN: AGES_ERR_STATE unless waiting for the host with this serial. */
    ages_result (AGES_CALL *complete)(ages_plugin_ctx* ctx, ages_dialog_instance instance, uint32_t serial,
                                      const ages_dialog_result* result, const ages_view* commands,
                                      uint32_t* out_count);
    /* MAIN: re-evaluates the offered choices (after variables changed). Writes
     * CHOICES, with a new serial, only if the list changed. */
    ages_result (AGES_CALL *refresh)(ages_plugin_ctx* ctx, ages_dialog_instance instance,
                                     const ages_view* commands, uint32_t* out_count);
    /* MAIN: ends a waiting instance with END_ABORTED; no-op otherwise. */
    ages_result (AGES_CALL *abort)(ages_plugin_ctx* ctx, ages_dialog_instance instance,
                                   const ages_view* commands, uint32_t* out_count);

    /* READ */
    ages_result (AGES_CALL *instance_info)(ages_plugin_ctx* ctx, ages_dialog_instance instance,
                                           ages_dialog_instance_info* out_info);
    /* READ: writes up to `capacity` choices and sets *out_count to the number
     * there are (AGES_ERR_BUFFER_TOO_SMALL if that is more than capacity). */
    ages_result (AGES_CALL *choices_read)(ages_plugin_ctx* ctx, ages_dialog_instance instance,
                                          ages_dialog_choice* out_choices, uint32_t capacity,
                                          uint32_t* out_count);
    /* READ: live instances in creation-slot order, from index `first`. *out_count
     * is the total number of live instances. For debuggers. */
    ages_result (AGES_CALL *instance_list)(ages_plugin_ctx* ctx, uint32_t first, uint32_t capacity,
                                           ages_dialog_instance* out_instances, uint32_t* out_count);
} ages_dialog_api;
AGES_ASSERT_SIZE(ages_dialog_api, 8 + 14 * 8);

AGES_END_C

#endif /* AGES_DIALOG_H */
