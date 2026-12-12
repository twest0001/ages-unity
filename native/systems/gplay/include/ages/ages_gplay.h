/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_gplay.h - gameplay support: world conditions, targeting, smart object
 * interactions with behaviors, and property binding batches. Public C API of the
 * "gplay" system library. Design: docs/systems/gplay/DESIGN.md.
 *
 * Lead-owned contract. Change only through the lead; append, don't renumber.
 * The cooked asset layouts are in
 * native/systems/gplay/epic/include/ages/epic/ages_gplay_defs.h (derived).
 *
 * The library calls no other system. Collision queries, movement, smart object
 * and state machine calls are written out as jobs or commands that the host
 * runs, and the host feeds the results back.
 *
 * Engine-neutral. Positions are in the host's space and units; up, forward and
 * right come from ages_space. Time is in seconds.
 *
 * Threading (docs/ARCHITECTURE.md section 4):
 *   MAIN  never concurrent with any other call into this system;
 *   READ  concurrent with other READ and RANGE calls;
 *   RANGE job-safe over a disjoint index range.
 *
 * Every table function takes the plugin context first and returns ages_result.
 * Batch input functions apply every valid entry, skip the others, and return
 * the first error. Pointers inside input structs are only read during the call.
 */
#ifndef AGES_GPLAY_H
#define AGES_GPLAY_H

#include "ages/ages_plugin.h"
#include "ages/ages_tags.h"

AGES_BEGIN_C

#define AGES_GPLAY_API_MAJOR 1u
#define AGES_GPLAY_API_MINOR 0u
#define AGES_GPLAY_STATE_SCHEMA 1u

/* Limits (also answered by desc->query). */
#define AGES_GPLAY_MAX_WORLDS 64u
#define AGES_GPLAY_MAX_CONTEXT_SLOTS 32u     /* context slots of a condition query */
#define AGES_GPLAY_MAX_CONDITIONS 255u       /* conditions of one query */
#define AGES_GPLAY_MAX_VALUE_TAGS 64u        /* tags of one TAGS or TAGS_REF value */
#define AGES_GPLAY_MAX_INLINE_TAGS 8u        /* tags of one TAGS value */
#define AGES_GPLAY_MAX_TARGET_TASKS 32u      /* tasks of one targeting preset */
#define AGES_GPLAY_MAX_TARGETS 256u          /* targets of one request */
#define AGES_GPLAY_MAX_IGNORED 16u           /* ignored entities of one request */
#define AGES_GPLAY_MAX_SESSION_SLOTS 64u     /* slots mirrored per session */
#define AGES_GPLAY_MAX_BIND_BLOCKS 8u        /* memory blocks of one copy batch */

/* State chunk tags. */
#define AGES_GPLAY_CHUNK_WORLDS    AGES_FOURCC('G','W','L','D')
#define AGES_GPLAY_CHUNK_CONDS     AGES_FOURCC('G','C','N','D')
#define AGES_GPLAY_CHUNK_TARGETS   AGES_FOURCC('G','T','R','Q')
#define AGES_GPLAY_CHUNK_SESSIONS  AGES_FOURCC('G','I','S','N')

AGES_DEFINE_HANDLE(ages_gplay_world);
AGES_DEFINE_HANDLE(ages_gplay_cond_state);
AGES_DEFINE_HANDLE(ages_gplay_target_request);
AGES_DEFINE_HANDLE(ages_gplay_session);
AGES_DEFINE_HANDLE(ages_gplay_behavior);

typedef struct ages_gplay_world_desc {
    uint32_t size; uint32_t version; /* AGES_GPLAY_WORLD_DESC_VERSION */
    uint32_t cond_capacity;          /* hint, 0 = default */
    uint32_t request_capacity;       /* hint, 0 = default */
    uint32_t session_capacity;       /* hint, 0 = default */
    uint32_t command_capacity;       /* hint, 0 = default */
} ages_gplay_world_desc;
#define AGES_GPLAY_WORLD_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_gplay_world_desc, 24);

/* ---- context values -------------------------------------------------------- */
#define AGES_GPLAY_VALUE_NONE     0u
#define AGES_GPLAY_VALUE_BOOL     1u /* words[0]: 0 or 1 */
#define AGES_GPLAY_VALUE_I32      2u /* words[0] */
#define AGES_GPLAY_VALUE_F32      3u /* words[0]: float bits */
#define AGES_GPLAY_VALUE_VEC3     4u /* words[0..2]: float bits */
#define AGES_GPLAY_VALUE_ENTITY   5u /* words[0] low, words[1] high */
#define AGES_GPLAY_VALUE_TAGS     6u /* count <= 8 explicit tag ids in words */
#define AGES_GPLAY_VALUE_TAGS_REF 7u /* count explicit tag ids at tags */

typedef struct ages_gplay_value {
    uint32_t type;           /* AGES_GPLAY_VALUE_* */
    uint32_t count;          /* TAGS and TAGS_REF: number of ids; else 0 */
    const uint32_t* tags;    /* TAGS_REF only; null otherwise */
    uint32_t words[8];
} ages_gplay_value;
AGES_ASSERT_SIZE(ages_gplay_value, 48);

/* ---- world conditions ------------------------------------------------------ */
typedef struct ages_gplay_cond_write {
    ages_gplay_cond_state state;
    uint32_t slot;           /* context slot index; must be PERSISTENT */
    uint32_t _pad0;
    ages_gplay_value value;  /* the library copies it, tags included */
} ages_gplay_cond_write;
AGES_ASSERT_SIZE(ages_gplay_cond_write, 64);

/* ---- targeting ------------------------------------------------------------- */
#define AGES_GPLAY_TARGET_IMMEDIATE 1u /* the host drives it to completion in the same frame */

typedef struct ages_gplay_target_desc {
    uint32_t size; uint32_t version; /* AGES_GPLAY_TARGET_DESC_VERSION */
    uint64_t preset_id;              /* registered AGTP asset */
    uint64_t user;
    uint64_t instigator;             /* entity id, 0 = none */
    uint64_t source;                 /* entity id, 0 = none */
    ages_transform source_transform; /* the source's transform */
    ages_quat aim;                   /* view rotation used by traces */
    ages_vec3 source_location;       /* used when source is 0 */
    uint32_t flags;                  /* AGES_GPLAY_TARGET_* */
    uint32_t ignored_count;          /* <= AGES_GPLAY_MAX_IGNORED */
    uint32_t _pad0;
    const uint64_t* ignored;         /* entity ids dropped from every hit list */
} ages_gplay_target_desc;
#define AGES_GPLAY_TARGET_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_gplay_target_desc, 136);

#define AGES_GPLAY_STATUS_PENDING      0u /* target_step_range advances it */
#define AGES_GPLAY_STATUS_WAITING_HOST 1u /* a job is out; target_resolve answers it */
#define AGES_GPLAY_STATUS_COMPLETE     2u /* results are final until target_release */

/* The caller sets size and version before target_info. */
typedef struct ages_gplay_target_info {
    uint32_t size; uint32_t version; /* AGES_GPLAY_TARGET_INFO_VERSION */
    uint64_t preset_id;
    uint64_t user;
    uint32_t status;                 /* AGES_GPLAY_STATUS_* */
    uint32_t task_index;             /* current task */
    uint32_t target_count;
    uint32_t flags;                  /* AGES_GPLAY_TARGET_* */
} ages_gplay_target_info;
#define AGES_GPLAY_TARGET_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_gplay_target_info, 40);

#define AGES_GPLAY_JOB_OVERLAP     1u /* all entities touching the shape at start */
#define AGES_GPLAY_JOB_RAYCAST     2u /* line from start to end */
#define AGES_GPLAY_JOB_SWEEP       3u /* shape moved from start to end */
#define AGES_GPLAY_JOB_DISTANCE    4u /* distance from start to each target's collider */
#define AGES_GPLAY_JOB_HOST_SELECT 5u /* host_kind appends targets */
#define AGES_GPLAY_JOB_HOST_FILTER 6u /* host_kind keeps or drops each target */
#define AGES_GPLAY_JOB_HOST_SCORE  7u /* host_kind scores each target */

#define AGES_GPLAY_GEOM_LINE    0u
#define AGES_GPLAY_GEOM_BOX     1u /* half_extents, rot */
#define AGES_GPLAY_GEOM_SPHERE  2u /* radius */
#define AGES_GPLAY_GEOM_CAPSULE 3u /* radius, half_height along axis */
#define AGES_GPLAY_GEOM_SOURCE  4u /* the source entity's own collider */

#define AGES_GPLAY_JOB_MULTI   1u /* report every hit, not only the first */
#define AGES_GPLAY_JOB_COMPLEX 2u /* use detailed collision */

/* At most one job per request is out at a time. */
typedef struct ages_gplay_target_job {
    ages_gplay_target_request request;
    uint32_t kind;          /* AGES_GPLAY_JOB_* */
    uint32_t task_index;
    uint32_t geom;          /* AGES_GPLAY_GEOM_* */
    uint32_t flags;         /* AGES_GPLAY_JOB_MULTI | COMPLEX */
    uint32_t filter_id;     /* host collision filter */
    uint32_t host_kind;     /* HOST_* jobs */
    ages_vec3 start;
    ages_vec3 end;          /* equals start for an overlap */
    ages_quat rot;
    ages_vec3 half_extents;
    float radius;
    float half_height;
    ages_vec3 axis;         /* capsule axis in world space */
    uint32_t target_count;  /* current targets (DISTANCE, HOST_FILTER, HOST_SCORE) */
    uint32_t _pad0;
} ages_gplay_target_job;
AGES_ASSERT_SIZE(ages_gplay_target_job, 112);

typedef struct ages_gplay_target_hit {
    uint64_t entity;
    ages_vec3 point;           /* impact point */
    ages_vec3 normal;
    float distance;            /* along the query */
    float score;               /* written by sort tasks; ignored on input */
    ages_vec3 entity_location; /* used by distance sorts and the cylinder check */
    uint32_t flags;            /* 0 */
    ages_tag_set tags;         /* the entity's tags, matched by class filters */
} ages_gplay_target_hit;
AGES_ASSERT_SIZE(ages_gplay_target_hit, 88);

/* The answer to one job. OVERLAP, RAYCAST, SWEEP, HOST_SELECT: count hits.
 * DISTANCE, HOST_SCORE: count == job.target_count values, in target order.
 * HOST_FILTER: count == job.target_count keep flags, in target order. */
typedef struct ages_gplay_target_reply {
    ages_gplay_target_request request;
    uint32_t task_index;                /* as in the job; others are dropped */
    uint32_t count;
    const ages_gplay_target_hit* hits;
    const float* values;
    const uint8_t* keep;
} ages_gplay_target_reply;
AGES_ASSERT_SIZE(ages_gplay_target_reply, 40);

/* ---- interactions ---------------------------------------------------------- */
/* Slot state at session begin; the library mirrors it from then on. */
typedef struct ages_gplay_slot_snapshot {
    uint32_t slot;
    uint32_t enabled;
    ages_tag_set tags;      /* runtime slot tags */
} ages_gplay_slot_snapshot;
AGES_ASSERT_SIZE(ages_gplay_slot_snapshot, 40);

#define AGES_GPLAY_SESSION_MOVE_TO 1u /* move the agent to the slot first */

typedef struct ages_gplay_session_desc {
    uint32_t size; uint32_t version; /* AGES_GPLAY_SESSION_DESC_VERSION */
    uint64_t interaction_id;         /* registered AGIA asset */
    uint64_t object_def_id;          /* registered AGOD asset, 0 = none */
    uint64_t agent;
    uint64_t object;                 /* smart object id */
    uint64_t claim;                  /* the host's claim on the slot */
    uint32_t slot;
    uint32_t flags;                  /* AGES_GPLAY_SESSION_* */
} ages_gplay_session_desc;
#define AGES_GPLAY_SESSION_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_gplay_session_desc, 56);

#define AGES_GPLAY_SESSION_EVENT_MOVE_SUCCEEDED   1u
#define AGES_GPLAY_SESSION_EVENT_MOVE_FAILED      2u
#define AGES_GPLAY_SESSION_EVENT_USE_FAILED       3u /* the host could not mark the claim in use */
#define AGES_GPLAY_SESSION_EVENT_BEHAVIOR_STARTED 4u /* the trigger returned success */
#define AGES_GPLAY_SESSION_EVENT_BEHAVIOR_REFUSED 5u
#define AGES_GPLAY_SESSION_EVENT_BEHAVIOR_ENDED   6u /* before STARTED: the session fails */
#define AGES_GPLAY_SESSION_EVENT_HSM_SUCCEEDED    7u
#define AGES_GPLAY_SESSION_EVENT_HSM_FAILED       8u
#define AGES_GPLAY_SESSION_EVENT_ABORT            9u /* external abort */
#define AGES_GPLAY_SESSION_EVENT_INVALIDATED     10u /* the claim died: internal abort */

typedef struct ages_gplay_session_event {
    ages_gplay_session session;
    uint32_t kind;          /* AGES_GPLAY_SESSION_EVENT_* */
    uint32_t _pad0;
} ages_gplay_session_event;
AGES_ASSERT_SIZE(ages_gplay_session_event, 16);

#define AGES_GPLAY_SLOT_EVENT_TAG_ADDED   1u
#define AGES_GPLAY_SLOT_EVENT_TAG_REMOVED 2u
#define AGES_GPLAY_SLOT_EVENT_SENT        3u /* a slot event with tag and payload */
#define AGES_GPLAY_SLOT_EVENT_ENABLED     4u
#define AGES_GPLAY_SLOT_EVENT_DISABLED    5u

/* Smart object slot changes, applied to every session that mirrors the object. */
typedef struct ages_gplay_slot_event {
    uint64_t object;
    uint32_t slot;
    uint32_t kind;          /* AGES_GPLAY_SLOT_EVENT_* */
    uint32_t tag;
    uint32_t _pad0;
    uint64_t payload;
} ages_gplay_slot_event;
AGES_ASSERT_SIZE(ages_gplay_slot_event, 32);

#define AGES_GPLAY_TASK_ENTER 1u
#define AGES_GPLAY_TASK_EXIT  2u

#define AGES_GPLAY_EXIT_RUNNING   0u /* interrupted before it completed */
#define AGES_GPLAY_EXIT_SUCCEEDED 1u
#define AGES_GPLAY_EXIT_FAILED    2u

/* A state machine task command of the session, forwarded by the host. */
typedef struct ages_gplay_task_event {
    ages_gplay_session session;
    uint32_t kind;          /* AGES_GPLAY_TASK_ENTER / EXIT */
    uint32_t task_kind;     /* looked up in the interaction asset */
    uint32_t task_index;
    uint32_t activation;
    uint32_t exit_status;   /* EXIT: AGES_GPLAY_EXIT_* */
    uint32_t _pad0;
} ages_gplay_task_event;
AGES_ASSERT_SIZE(ages_gplay_task_event, 32);

#define AGES_GPLAY_CMD_MOVE_TO          1u
#define AGES_GPLAY_CMD_SOBJ_USE         2u
#define AGES_GPLAY_CMD_BEHAVIOR_TRIGGER 3u /* payload: behavior definition id */
#define AGES_GPLAY_CMD_BEHAVIOR_END     4u /* value: 1 = interrupted. session != 0: the session's behavior,
                                              payload: definition id; else payload: ages_gplay_behavior id */
#define AGES_GPLAY_CMD_HSM_START        5u /* payload: state machine asset id */
#define AGES_GPLAY_CMD_HSM_STOP         6u
#define AGES_GPLAY_CMD_SOBJ_RELEASE     7u
#define AGES_GPLAY_CMD_SLOT_TAG_ADD     8u /* tag */
#define AGES_GPLAY_CMD_SLOT_TAG_REMOVE  9u /* tag */
#define AGES_GPLAY_CMD_SLOT_EVENT      10u /* tag; payload 0, the host maps the tag to its data */
#define AGES_GPLAY_CMD_SLOT_SET_ENABLED 11u /* value: 0 or 1 */
#define AGES_GPLAY_CMD_HSM_EVENT       12u /* tag: event id; payload */
#define AGES_GPLAY_CMD_HSM_TASK_RESULT 13u /* task_index, activation; value: 1 succeeded, 2 failed */
#define AGES_GPLAY_CMD_HSM_PARAM       14u /* value: parameter index; payload: 32-bit value */
#define AGES_GPLAY_CMD_SESSION_ENDED   15u /* value: AGES_GPLAY_RESULT_*; tag: AGES_GPLAY_ABORT_* */

#define AGES_GPLAY_RESULT_SUCCEEDED 1u
#define AGES_GPLAY_RESULT_FAILED    2u
#define AGES_GPLAY_RESULT_ABORTED   3u

#define AGES_GPLAY_ABORT_UNSET    0u
#define AGES_GPLAY_ABORT_EXTERNAL 1u
#define AGES_GPLAY_ABORT_INTERNAL 2u

/* Work for the host, in the order it was produced. */
typedef struct ages_gplay_cmd {
    ages_gplay_session session; /* 0 for behavior commands outside a session */
    uint32_t kind;              /* AGES_GPLAY_CMD_* */
    uint32_t slot;
    uint64_t object;
    uint64_t agent;
    uint64_t claim;
    uint64_t payload;
    uint32_t tag;
    uint32_t value;
    uint32_t task_index;
    uint32_t activation;
} ages_gplay_cmd;
AGES_ASSERT_SIZE(ages_gplay_cmd, 64);

#define AGES_GPLAY_PHASE_MOVING    1u
#define AGES_GPLAY_PHASE_STARTING  2u /* behavior triggered, not yet confirmed */
#define AGES_GPLAY_PHASE_RUNNING   3u
#define AGES_GPLAY_PHASE_ENDED     4u

/* The caller sets size and version before session_info. */
typedef struct ages_gplay_session_info {
    uint32_t size; uint32_t version; /* AGES_GPLAY_SESSION_INFO_VERSION */
    uint64_t interaction_id;
    uint64_t agent;
    uint64_t object;
    uint32_t slot;
    uint32_t phase;                  /* AGES_GPLAY_PHASE_* */
    uint32_t result;                 /* AGES_GPLAY_RESULT_*, 0 while running */
    uint32_t abort_reason;           /* AGES_GPLAY_ABORT_* */
    uint32_t active_task_count;
    uint32_t _pad0;
} ages_gplay_session_info;
#define AGES_GPLAY_SESSION_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_gplay_session_info, 56);

/* One active behavior of an agent. */
typedef struct ages_gplay_behavior_info {
    ages_gplay_behavior behavior;
    uint64_t agent;
    uint64_t def_id;
    uint64_t user;
} ages_gplay_behavior_info;
AGES_ASSERT_SIZE(ages_gplay_behavior_info, 32);

/* ---- property binding batches ---------------------------------------------- */
typedef struct ages_gplay_bind_block {
    void* data;
    uint64_t size;          /* bytes; a copy outside it is skipped */
} ages_gplay_bind_block;
AGES_ASSERT_SIZE(ages_gplay_bind_block, 16);

/* ---- function table -------------------------------------------------------- */
typedef struct ages_gplay_api {
    uint32_t size; uint32_t version; /* sizeof(ages_gplay_api), AGES_GPLAY_API_MINOR */

    /* MAIN: the tag dictionary (AGTD blob, copied) used by tag queries,
     * tag matches and class filters. Replaces any previous one. */
    ages_result (AGES_CALL *dict_load)(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);
    /* MAIN: an AGCQ, AGTP, AGIA, AGOD or AGBB blob, told apart by its magic;
     * validated and copied. Assets are not part of the state blob; the host
     * re-registers them before state_load. Registering an id again with the same
     * bytes does nothing; with other bytes it is AGES_ERR_STATE while in use. */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, uint64_t asset_id, ages_cview blob);
    /* MAIN: AGES_ERR_STATE while a live object uses the asset. */
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, uint64_t asset_id);
    /* MAIN */
    ages_result (AGES_CALL *world_create)(ages_plugin_ctx* ctx, const ages_gplay_world_desc* desc,
                                          ages_gplay_world* out_world);
    /* MAIN */
    ages_result (AGES_CALL *world_destroy)(ages_plugin_ctx* ctx, ages_gplay_world world);
    /* MAIN: moves up to `capacity` oldest commands to out_cmds; call again
     * until *out_count < capacity. */
    ages_result (AGES_CALL *commands_drain)(ages_plugin_ctx* ctx, ages_gplay_world world,
                                            ages_gplay_cmd* out_cmds, uint32_t capacity, uint32_t* out_count);

    /* MAIN */
    ages_result (AGES_CALL *cond_state_create)(ages_plugin_ctx* ctx, ages_gplay_world world, uint64_t asset_id,
                                               uint64_t user, ages_gplay_cond_state* out_state);
    /* MAIN */
    ages_result (AGES_CALL *cond_state_destroy)(ages_plugin_ctx* ctx, ages_gplay_world world,
                                                ages_gplay_cond_state state);
    /* MAIN: AGES_ERR_STATE if a persistent slot a condition reads was never written. */
    ages_result (AGES_CALL *cond_activate)(ages_plugin_ctx* ctx, ages_gplay_world world,
                                           ages_gplay_cond_state state);
    /* MAIN */
    ages_result (AGES_CALL *cond_deactivate)(ages_plugin_ctx* ctx, ages_gplay_world world,
                                             ages_gplay_cond_state state);
    /* MAIN: writes persistent slots and invalidates the cached results of the
     * conditions that read them. A value of type NONE clears the slot. */
    ages_result (AGES_CALL *cond_write)(ages_plugin_ctx* ctx, ages_gplay_world world,
                                        const ages_gplay_cond_write* writes, uint32_t count);
    /* RANGE: evaluates states[i] (ages_gplay_cond_state) for i in [begin, end).
     * values (ages_gplay_value) holds value_stride entries per item: entry k of
     * item i is the k-th DYNAMIC slot of its schema. results (int32_t) gets 0 or
     * 1 at element i. A state must not appear twice in concurrent calls. */
    ages_result (AGES_CALL *cond_eval_range)(ages_plugin_ctx* ctx, ages_gplay_world world, const ages_cview* states,
                                             const ages_cview* values, uint32_t value_stride,
                                             uint32_t begin, uint32_t end, const ages_view* results);
    /* READ: "IF a AND (b OR NOT c)". out_len excludes the NUL;
     * AGES_ERR_BUFFER_TOO_SMALL sets out_len to the size needed. */
    ages_result (AGES_CALL *cond_describe)(ages_plugin_ctx* ctx, uint64_t asset_id,
                                           char* out_utf8, uint32_t capacity, uint32_t* out_len);
    /* READ: one line per problem of an AGCQ blob; empty when valid. */
    ages_result (AGES_CALL *cond_validate)(ages_plugin_ctx* ctx, ages_cview blob,
                                           char* out_utf8, uint32_t capacity, uint32_t* out_len);

    /* MAIN */
    ages_result (AGES_CALL *target_start)(ages_plugin_ctx* ctx, ages_gplay_world world,
                                          const ages_gplay_target_desc* desc, ages_gplay_target_request* out_request);
    /* MAIN: cancels a running request or releases a completed one. */
    ages_result (AGES_CALL *target_release)(ages_plugin_ctx* ctx, ages_gplay_world world,
                                            ages_gplay_target_request request);
    /* READ: live requests; the dense order is creation slot order. */
    ages_result (AGES_CALL *target_count)(ages_plugin_ctx* ctx, ages_gplay_world world, uint32_t* out_count);
    /* RANGE: advances requests [begin, end) until each needs the host or
     * completes. Writes their jobs (ages_gplay_target_job), packed and in order,
     * to the start of `jobs`, and the number to *out_count.
     * jobs->count >= end - begin. */
    ages_result (AGES_CALL *target_step_range)(ages_plugin_ctx* ctx, ages_gplay_world world, uint32_t begin,
                                               uint32_t end, const ages_view* jobs, uint32_t* out_count);
    /* MAIN */
    ages_result (AGES_CALL *target_resolve)(ages_plugin_ctx* ctx, ages_gplay_world world,
                                            const ages_gplay_target_reply* replies, uint32_t count);
    /* READ */
    ages_result (AGES_CALL *target_info)(ages_plugin_ctx* ctx, ages_gplay_world world,
                                         ages_gplay_target_request request, ages_gplay_target_info* out_info);
    /* READ: the current targets, in order. AGES_ERR_BUFFER_TOO_SMALL sets
     * *out_count to the number needed. */
    ages_result (AGES_CALL *target_results)(ages_plugin_ctx* ctx, ages_gplay_world world,
                                            ages_gplay_target_request request, ages_gplay_target_hit* out_hits,
                                            uint32_t capacity, uint32_t* out_count);

    /* MAIN */
    ages_result (AGES_CALL *session_begin)(ages_plugin_ctx* ctx, ages_gplay_world world,
                                           const ages_gplay_session_desc* desc,
                                           const ages_gplay_slot_snapshot* slots, uint32_t slot_count,
                                           ages_gplay_session* out_session);
    /* MAIN: frees an ENDED session. AGES_ERR_STATE while it runs. */
    ages_result (AGES_CALL *session_release)(ages_plugin_ctx* ctx, ages_gplay_world world,
                                             ages_gplay_session session);
    /* MAIN */
    ages_result (AGES_CALL *sessions_post)(ages_plugin_ctx* ctx, ages_gplay_world world,
                                           const ages_gplay_session_event* events, uint32_t count);
    /* MAIN */
    ages_result (AGES_CALL *slots_post)(ages_plugin_ctx* ctx, ages_gplay_world world,
                                        const ages_gplay_slot_event* events, uint32_t count);
    /* MAIN */
    ages_result (AGES_CALL *tasks_post)(ages_plugin_ctx* ctx, ages_gplay_world world,
                                        const ages_gplay_task_event* events, uint32_t count);
    /* READ */
    ages_result (AGES_CALL *session_info)(ages_plugin_ctx* ctx, ages_gplay_world world,
                                          ages_gplay_session session, ages_gplay_session_info* out_info);

    /* MAIN: registers a behavior the host started outside a session. */
    ages_result (AGES_CALL *behavior_begin)(ages_plugin_ctx* ctx, ages_gplay_world world, uint64_t agent,
                                            uint64_t def_id, uint64_t user, ages_gplay_behavior* out_behavior);
    /* MAIN: the behavior ended by itself. */
    ages_result (AGES_CALL *behavior_end)(ages_plugin_ctx* ctx, ages_gplay_world world, ages_gplay_behavior behavior);
    /* MAIN: stops the agent's behaviors of def_id (0 = all) as interrupted, in
     * reverse registry order: one BEHAVIOR_END command each. The registry
     * removes by swap, as the original does, so this is newest first only until
     * a behavior has ended out of order. */
    ages_result (AGES_CALL *behavior_stop)(ages_plugin_ctx* ctx, ages_gplay_world world, uint64_t agent,
                                           uint64_t def_id);
    /* READ: the agent's active behaviors, in registry order. */
    ages_result (AGES_CALL *behaviors_list)(ages_plugin_ctx* ctx, ages_gplay_world world, uint64_t agent,
                                            ages_gplay_behavior_info* out_infos, uint32_t capacity,
                                            uint32_t* out_count);

    /* READ: whether src_type copies to dst_type (incompatible, compatible or
     * promotable) and the copy type (values in ages_gplay_defs.h). */
    ages_result (AGES_CALL *bind_compat)(ages_plugin_ctx* ctx, uint32_t src_type, uint32_t dst_type,
                                         uint32_t* out_compat, uint32_t* out_copy_type);
    /* RANGE: runs the AGBB batch for instances [begin, end). Instance i uses
     * blocks[i * n .. i * n + n) (ages_gplay_bind_block), n = the batch's
     * block count. */
    ages_result (AGES_CALL *bind_copy_range)(ages_plugin_ctx* ctx, uint64_t asset_id, const ages_cview* blocks,
                                             uint32_t begin, uint32_t end);
} ages_gplay_api;
AGES_ASSERT_SIZE(ages_gplay_api, 8 + 33 * 8);

AGES_END_C

#endif /* AGES_GPLAY_H */
