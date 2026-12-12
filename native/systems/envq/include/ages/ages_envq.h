/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_envq.h - environment queries and perception: public C API of the "envq"
 * system library (docs/systems/envq/DESIGN.md).
 *
 * Two halves share one world and one entity table:
 *   - queries: a query template (options; each option is a generator plus
 *     tests) runs against the world and returns scored items (points or
 *     entities). Runs are incremental: the host steps every running query in
 *     RANGE jobs, executes the collision and navigation queries the steps ask
 *     for in batches, and feeds the results back (rounds).
 *   - perception: listeners with senses (sight, hearing, touch, damage, team,
 *     prediction, host) turn entity motion and reported events into stimuli,
 *     remember them per entity and sense, age and forget them. Sight asks the
 *     host for line-of-sight checks in one batch per update.
 *
 * The template model, sense configurations and every enum value live in the
 * derived header native/systems/envq/epic/include/ages/epic/ages_envq_defs.h
 * (EULA-only). This header never includes it: functions that take those
 * structs take `const void*`.
 *
 * Engine-neutral. Positions are in the host's space and units. Directions that
 * matter (horizontal distance, heading, ring angles, height offsets,
 * projections) come from host->space; nothing assumes an axis or handedness.
 * Entities are host ids (any nonzero uint64, e.g. an engine object id); query
 * instances, listeners and worlds are library handles.
 *
 * Threading (docs/ARCHITECTURE.md section 4):
 *   MAIN  never concurrent with any other call into this system;
 *   READ  concurrent with other READ and RANGE calls;
 *   RANGE job-safe over a disjoint index range; no allocation, no callback.
 *
 * Every table function takes the plugin context first and returns ages_result.
 */
#ifndef AGES_ENVQ_H
#define AGES_ENVQ_H

#include "ages/ages_plugin.h"
#include "ages/ages_tags.h" /* ages_tag_set */

AGES_BEGIN_C

#define AGES_ENVQ_API_MAJOR 1u
#define AGES_ENVQ_API_MINOR 0u
#define AGES_ENVQ_STATE_SCHEMA 1u

/* Limits (also answered by desc->query under the same names in lower case,
 * e.g. "max_worlds"). */
#define AGES_ENVQ_MAX_WORLDS          64u
#define AGES_ENVQ_MAX_ENTITIES        1048576u /* per world */
#define AGES_ENVQ_MAX_QUERIES         65536u   /* live query instances per world */
#define AGES_ENVQ_MAX_LISTENERS       65536u   /* per world */
#define AGES_ENVQ_MAX_CONTEXT_VALUES  4096u    /* per run */
#define AGES_ENVQ_MAX_PARAMS          64u      /* per run */
#define AGES_ENVQ_MAX_TEMPLATES       65536u   /* per context */

AGES_DEFINE_HANDLE(ages_envq_world);
AGES_DEFINE_HANDLE(ages_envq_query);
AGES_DEFINE_HANDLE(ages_envq_listener);

/* ---- worlds ---------------------------------------------------------------- */
/* Zero means "default" for every tuning field. Defaults are the 5.9 values,
 * with centimetre constants scaled to host units by space.meters_per_unit. */
typedef struct ages_envq_world_desc {
    uint32_t size; uint32_t version;   /* AGES_ENVQ_WORLD_DESC_VERSION */
    float    cell_size;                /* entity spatial hash cell edge, host units; > 0 */
    uint32_t entity_capacity;          /* hints, 0 = default */
    uint32_t query_capacity;
    uint32_t listener_capacity;
    uint32_t event_capacity;
    uint32_t max_queries_per_frame;    /* query slots per frame (breadth-first rotation), 0 = all */
    uint64_t seed;                     /* random-best picks: each run's stream comes from (seed, run seed or query id) */
    float    perception_aging_rate;    /* seconds between stimulus aging passes, 0 = 0.3 */
    float    speed_of_sound;           /* hearing delay = distance / speed (host units/s), 0 = no delay */
    uint32_t max_los_per_update;       /* sight line-of-sight requests per perception update, 0 = 10 */
    float    high_importance_distance; /* sight query priority distance, 0 = 300 cm */
    float    max_query_importance;     /* 0 = 60 */
    float    sight_limit_query_importance; /* 0 = 10 */
    uint32_t sight_channel;            /* opaque host collision id copied into every line-of-sight request */
    uint32_t _pad0;
} ages_envq_world_desc;
#define AGES_ENVQ_WORLD_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_envq_world_desc, 72);

/* Team attitude override: how team_a regards team_b (directional). Without an
 * override the 5.9 default applies: same team friendly, different teams
 * hostile. Teams are 0..255; 255 is "no team". Attitude values are
 * AGES_ENVQ_ATTITUDE_* (ages_envq_defs.h). */
typedef struct ages_envq_attitude {
    uint32_t team_a;
    uint32_t team_b;
    int32_t  attitude;
    uint32_t _pad0;
} ages_envq_attitude;
AGES_ASSERT_SIZE(ages_envq_attitude, 16);

/* One node of a world's tag hierarchy (same layout as ages_sobj_tag_def).
 * id = ages_tag_id(full dotted name); parent_id 0 = root. The tags test treats
 * an entity tag as also having every ancestor. */
typedef struct ages_envq_tag_def {
    uint32_t id;
    uint32_t parent_id;
} ages_envq_tag_def;
AGES_ASSERT_SIZE(ages_envq_tag_def, 8);

/* ---- entities ---------------------------------------------------------------- */
/* ages_envq_entity_desc.flags */
#define AGES_ENVQ_ENTITY_SIGHT_TARGET    1u /* a sight stimulus source (5.9: registered pawns / stimuli sources) */
#define AGES_ENVQ_ENTITY_HOST_VISIBILITY 2u /* line of sight is decided by host code (5.9 IAISightTargetInterface) */

/* An entity the queries and senses can see: a candidate item, a querier, a
 * listener's body, a stimulus source. */
typedef struct ages_envq_entity_desc {
    uint64_t  id;           /* host id, nonzero; upsert replaces an existing entity */
    ages_vec3 pos;
    uint32_t  team;         /* 0..255, 255 = no team */
    ages_quat rot;          /* facing: rot * space.forward */
    ages_vec3 velocity;     /* host units/s (prediction sense) */
    uint32_t  flags;        /* AGES_ENVQ_ENTITY_* */
    ages_vec3 sight_offset; /* host axes, added to pos for line-of-sight targets */
    uint32_t  category;     /* entities generator filter (a tag id, 5.9's actor class), 0 = none */
    ages_tag_set tags;      /* explicit tags for the tags test; ancestors come from tags_define */
} ages_envq_entity_desc;
AGES_ASSERT_SIZE(ages_envq_entity_desc, 104);

/* Per-frame motion of existing entities. */
typedef struct ages_envq_entity_motion {
    uint64_t  id;
    ages_vec3 pos;
    float     _pad0;
    ages_quat rot;
    ages_vec3 velocity;
    float     _pad1;
} ages_envq_entity_motion;
AGES_ASSERT_SIZE(ages_envq_entity_motion, 56);

/* ---- query runs ------------------------------------------------------------- */
/* A named parameter (5.9 FEnvNamedValue). Ints and bools are passed as floats. */
typedef struct ages_envq_param {
    uint32_t name;  /* ages_name_id(parameter name) */
    float    value;
} ages_envq_param;
AGES_ASSERT_SIZE(ages_envq_param, 8);

/* One value of a host context (5.9 context classes are host code). A context
 * id may appear several times: each row is one value. */
#define AGES_ENVQ_CTXV_HAS_ROTATION 1u
#define AGES_ENVQ_CTXV_HAS_ENTITY   2u
typedef struct ages_envq_context_value {
    uint32_t  context; /* context id >= AGES_ENVQ_CTX_FIRST_HOST (ages_envq_defs.h) */
    uint32_t  flags;   /* AGES_ENVQ_CTXV_* */
    uint64_t  entity;  /* with HAS_ENTITY (ignored by traces, read by entity-based tests) */
    ages_vec3 pos;
    float     _pad0;
    ages_quat rot;     /* with HAS_ROTATION, else identity */
} ages_envq_context_value;
AGES_ASSERT_SIZE(ages_envq_context_value, 48);

/* ages_envq_run_desc.flags */
#define AGES_ENVQ_RUN_DEBUG 1u /* keep per-item test values for query_debug_* (5.9 EQS debugger data) */

typedef struct ages_envq_run_desc {
    uint32_t size; uint32_t version;   /* AGES_ENVQ_RUN_DESC_VERSION */
    uint64_t template_id;              /* registered with template_register */
    int32_t  mode;                     /* AGES_ENVQ_RUN_* (ages_envq_defs.h) */
    uint32_t flags;                    /* AGES_ENVQ_RUN_* above */
    uint64_t querier;                  /* entity id; its live pose is the querier context. 0 = use querier_pos/rot */
    ages_vec3 querier_pos;
    uint32_t  querier_team;            /* used when querier is 0 */
    ages_quat querier_rot;
    ages_envq_listener listener;       /* perceived generator; null = the listener whose body is `querier` */
    uint64_t seed;                     /* random-best stream, 0 = derived from the world seed and the query id */
    uint64_t user;                     /* returned in events and query_info */
    uint32_t param_count;              /* <= AGES_ENVQ_MAX_PARAMS */
    uint32_t context_count;            /* <= AGES_ENVQ_MAX_CONTEXT_VALUES */
    const ages_envq_param* params;           /* copied */
    const ages_envq_context_value* contexts; /* copied */
} ages_envq_run_desc;
#define AGES_ENVQ_RUN_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_envq_run_desc, 112);

/* What a template needs from the host. */
#define AGES_ENVQ_TPL_USES_PERCEPTION 1u /* has a perceived generator */
typedef struct ages_envq_template_info {
    uint32_t size; uint32_t version;   /* the caller sets these; AGES_ENVQ_TEMPLATE_INFO_VERSION */
    uint32_t option_count;
    uint32_t generator_count;
    uint32_t test_count;
    uint32_t max_items;
    uint32_t request_kinds;            /* bit (1u << AGES_ENVQ_REQ_*) for every request kind it may emit */
    uint32_t flags;                    /* AGES_ENVQ_TPL_* */
    uint32_t context_count;            /* distinct host contexts referenced (first 16 listed) */
    uint32_t contexts[16];
    uint32_t param_count;              /* distinct parameter names referenced (first 16 listed) */
    uint32_t params[16];
} ages_envq_template_info;
#define AGES_ENVQ_TEMPLATE_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_envq_template_info, 168);

/* ---- the host-query protocol (rounds) ---------------------------------------
 * Per frame:
 *   query_frame_begin (MAIN)            -> slot_count
 *   round 0..R: query_step_range (RANGE over slots [0, slot_count))
 *               if every request count is 0: stop
 *               host executes the requests (any order, any threads) and writes
 *               results[i] for every request[i] it was given
 *   query_frame_end (MAIN)              -> finished queries become events
 * Slot s writes its requests at requests[s * request_capacity ...] and their
 * number at request_counts[s]. In the next round, results must sit at the same
 * indices. A request left unanswered when the frame ends (the host ran out of
 * rounds) is asked again in round 0 of the next frame: the query never skips a
 * check. Steps are deterministic: the same requests, results and budgets give
 * the same outcome on every machine. */
#define AGES_ENVQ_REQ_NONE         0
#define AGES_ENVQ_REQ_TRACE_TEST   1  /* shape sweep a->b: hit? (trace test) */
#define AGES_ENVQ_REQ_TRACE_HIT    2  /* shape sweep a->b: hit? and where (shape position at the hit) */
#define AGES_ENVQ_REQ_OVERLAP      3  /* shape at a: anything overlapping? */
#define AGES_ENVQ_REQ_NAV_PROJECT  4  /* nearest navigation point to a within extent (x, y horizontal, z along up) */
#define AGES_ENVQ_REQ_NAV_RAYCAST  5  /* navigation raycast a->b: hit? and where it stopped (b if no hit) */
#define AGES_ENVQ_REQ_NAV_LEDGES   6  /* navigation raycast a->b; on a hit, a geometry trace decides wall vs ledge:
                                         hit=1 keeps the point at pos, hit=0 drops it */
#define AGES_ENVQ_REQ_PATH         7  /* path a->b on navigation, no partial paths; within max_distance if > 0:
                                         hit = found, value = cost or length (flags), pos = path end */
#define AGES_ENVQ_REQ_VOLUME       8  /* is a inside any volume of host set `filter`? */
#define AGES_ENVQ_REQ_HOST_TEST    9  /* host test `filter` on the item at a (entity in ignore_b): hit or value */
#define AGES_ENVQ_REQ_KIND_COUNT  10

/* ages_envq_host_request.flags (low 8 bits carry AGES_ENVQ_TRACE_COMPLEX/ONLY_BLOCKING) */
#define AGES_ENVQ_REQF_PATH_COST    0x100u /* REQ_PATH: value = path cost (else length) */
#define AGES_ENVQ_REQF_BOOL         0x200u /* REQ_HOST_TEST: a bool test (read hit, not value) */
#define AGES_ENVQ_REQF_COMPLEX_VOLUME 0x400u /* REQ_VOLUME: exact shape, not bounds (bDoComplexVolumeTest) */

typedef struct ages_envq_host_request {
    int32_t   kind;      /* AGES_ENVQ_REQ_* */
    int32_t   shape;     /* AGES_ENVQ_SHAPE_* for sweeps, AGES_ENVQ_OVERLAP_* for overlaps */
    uint32_t  channel;   /* opaque host collision id from the template */
    uint32_t  flags;     /* AGES_ENVQ_REQF_* and trace flags */
    ages_vec3 a;         /* start, point, or path start */
    uint32_t  filter;    /* navigation filter id, volume set id or host test id */
    ages_vec3 b;         /* end or path end */
    uint32_t  slot;      /* the query slot that asked (query_frame_slots maps it to a handle) */
    ages_vec3 extent;    /* half extents in the shape frame: sphere radius = x; capsule radius = x, half height = z */
    float     max_distance; /* REQ_PATH: path distance limit, 0 = none */
    ages_quat rot;       /* shape frame (box sweeps face along a->b with up kept); identity otherwise */
    uint64_t  ignore_a;  /* entity whose colliders the query ignores (querier or context), 0 = none */
    uint64_t  ignore_b;  /* second ignored entity (the item's entity), 0 = none */
} ages_envq_host_request;
AGES_ASSERT_SIZE(ages_envq_host_request, 96);

/* ages_envq_host_result.flags */
#define AGES_ENVQ_RESF_SKIP 1u /* the test does not apply to this item (5.9 skipped item / no volumes) */

typedef struct ages_envq_host_result {
    uint32_t  hit;   /* bool outcome of the request kind */
    uint32_t  flags; /* AGES_ENVQ_RESF_* */
    ages_vec3 pos;   /* hit, projected, stopped or path-end position (kinds that have one) */
    float     value; /* path cost or length, host test value */
} ages_envq_host_result;
AGES_ASSERT_SIZE(ages_envq_host_result, 24);

/* Input of query_step_range. Passed by pointer (no by-value struct > 8 bytes in RANGE calls). */
typedef struct ages_envq_step_packet {
    uint32_t size; uint32_t version;   /* AGES_ENVQ_STEP_PACKET_VERSION */
    ages_envq_world world;
    uint32_t round;                    /* 0 on the frame's first round: results are not read */
    uint32_t request_capacity;         /* requests per slot per round, >= 1 */
    uint32_t item_budget;              /* item evaluations one slot may make per frame, summed over rounds; 0 = unlimited
                                          (replaces 5.9's 10 ms time slice, so results never depend on the clock) */
    uint32_t _pad0;
    ages_view  requests;               /* ages_envq_host_request, count >= slot_count * request_capacity */
    ages_view  request_counts;         /* uint32_t per slot, written */
    ages_cview results;                /* ages_envq_host_result, the previous round's layout */
} ages_envq_step_packet;
#define AGES_ENVQ_STEP_PACKET_VERSION 1u
AGES_ASSERT_SIZE(ages_envq_step_packet, 104);

/* ---- query outputs ---------------------------------------------------------- */
typedef struct ages_envq_query_event {
    ages_envq_query query;
    uint64_t user;
    int32_t  status;      /* AGES_ENVQ_STATUS_* */
    uint32_t item_count;
} ages_envq_query_event;
AGES_ASSERT_SIZE(ages_envq_query_event, 24);

typedef struct ages_envq_query_info {
    uint32_t size; uint32_t version;   /* the caller sets these; AGES_ENVQ_QUERY_INFO_VERSION */
    int32_t  status;                   /* AGES_ENVQ_STATUS_* */
    int32_t  mode;                     /* AGES_ENVQ_RUN_* */
    uint32_t option_index;             /* authored index of the option that produced the result */
    uint32_t item_count;               /* result items once finished */
    uint64_t template_id;
    uint64_t user;
    uint32_t frames;                   /* frames the query has been stepped in */
    uint32_t host_requests;            /* host requests issued so far */
    uint32_t flags;                    /* AGES_ENVQ_QINFO_* */
    uint32_t _pad0;
} ages_envq_query_info;
#define AGES_ENVQ_QUERY_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_envq_query_info, 56);
/* ages_envq_query_info.flags */
#define AGES_ENVQ_QINFO_TRUNCATED 1u /* a generator made more items than the reservation (max_items or the
                                        bound taken at query_run); the extra items, last in generation order, were dropped */
#define AGES_ENVQ_QINFO_MISSING_PARAM 2u /* the template read a parameter the run did not supply; it read as 0 */

/* A result item, best first. Single-result modes return one. */
typedef struct ages_envq_result_item {
    ages_vec3 pos;
    float     score;     /* normalized to 0..1 where the mode and option normalize */
    ages_quat rot;       /* oriented points and entities; identity for points */
    uint64_t  entity;    /* entity items, else 0 */
    int32_t   item_type; /* AGES_ENVQ_ITEM_* */
    uint32_t  _pad0;
} ages_envq_result_item;
AGES_ASSERT_SIZE(ages_envq_result_item, 48);

/* Debug view of one generated item (AGES_ENVQ_RUN_DEBUG). */
typedef struct ages_envq_debug_item {
    uint32_t  item;        /* generation order */
    int32_t   failed_test; /* index into query_debug_tests' list, -1 = passed */
    float     score;       /* total before final normalization */
    uint32_t  valid;
    ages_vec3 pos;
    uint32_t  _pad0;
    uint64_t  entity;
} ages_envq_debug_item;
AGES_ASSERT_SIZE(ages_envq_debug_item, 40);

/* ---- perception ------------------------------------------------------------- */
typedef struct ages_envq_listener_desc {
    uint32_t size; uint32_t version;   /* AGES_ENVQ_LISTENER_DESC_VERSION */
    uint64_t body;                     /* entity that is the listener's body (ignored by its own sight checks), 0 = none */
    uint32_t team;                     /* 0..255, 255 = no team */
    uint32_t _pad0;
    const void* config;                /* const ages_envq_listener_config* (ages_envq_defs.h); copied */
    uint64_t user;                     /* returned in perception events */
} ages_envq_listener_desc;
#define AGES_ENVQ_LISTENER_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_envq_listener_desc, 40);

/* Per-frame view point of a listener (5.9 GetActorEyesViewPoint). */
typedef struct ages_envq_listener_view {
    ages_envq_listener listener;
    ages_vec3 eye;
    ages_vec3 dir; /* unit view direction */
} ages_envq_listener_view;
AGES_ASSERT_SIZE(ages_envq_listener_view, 32);

/* Reported events (5.9 MakeNoise / ReportDamageEvent / ReportTouchEvent /
 * team broadcasts / prediction requests / Blueprint-sense stimuli). Fields
 * that a kind does not list are ignored. */
#define AGES_ENVQ_SENSE_EVENT_NOISE      1 /* location, strength = loudness, range = max range (0 = none), tag, team, instigator */
#define AGES_ENVQ_SENSE_EVENT_TOUCH      2 /* listener touched instigator at location; team = instigator's team */
#define AGES_ENVQ_SENSE_EVENT_DAMAGE     3 /* listener damaged by instigator: strength = amount, location = event, location2 = hit, tag */
#define AGES_ENVQ_SENSE_EVENT_TEAM       4 /* team = broadcasting team, instigator = the enemy, location = its last known location,
                                              location2 = broadcast origin, range, strength, age = information age */
#define AGES_ENVQ_SENSE_EVENT_PREDICTION 5 /* listener predicts instigator `range` seconds ahead (pos + velocity * t) */
#define AGES_ENVQ_SENSE_EVENT_HOST       6 /* a stimulus of `sense` for listener from instigator: strength, location,
                                              location2 = receiver location, tag; flags FAILED = sensing failed */
#define AGES_ENVQ_SENSE_EVENT_FAILED     1u /* flags */

typedef struct ages_envq_sense_event {
    int32_t   kind;       /* AGES_ENVQ_SENSE_EVENT_* */
    uint32_t  tag;        /* ages_name_id(tag), 0 = none */
    uint64_t  instigator; /* entity id */
    ages_envq_listener listener;
    ages_vec3 location;
    float     strength;
    ages_vec3 location2;
    float     range;
    uint32_t  team;
    int32_t   sense;      /* HOST: AGES_ENVQ_SENSE_* */
    float     age;
    uint32_t  flags;      /* AGES_ENVQ_SENSE_EVENT_FAILED */
} ages_envq_sense_event;
AGES_ASSERT_SIZE(ages_envq_sense_event, 72);

/* Line-of-sight request from a perception update (sight). */
#define AGES_ENVQ_LOS_HOST_VISIBILITY 1u /* the target asked for host visibility: answer `visible`, `seen_location`, `strength` */
#define AGES_ENVQ_LOS_WAS_VISIBLE     2u /* the listener saw the target at its last check */
typedef struct ages_envq_los_request {
    ages_vec3 from;        /* listener eye */
    uint32_t  flags;       /* AGES_ENVQ_LOS_* */
    ages_vec3 to;          /* target position + sight offset */
    uint32_t  channel;     /* world desc sight_channel */
    uint64_t  ignore_entity; /* the listener's body */
    uint64_t  target_entity;
    ages_envq_listener listener;
} ages_envq_los_request;
AGES_ASSERT_SIZE(ages_envq_los_request, 56);

/* results[i] answers requests[i]. A plain request is visible when nothing was
 * hit or the hit belongs to the target (the host maps colliders to the entity
 * that owns them). */
typedef struct ages_envq_los_result {
    uint32_t  hit;           /* the line was blocked */
    uint32_t  visible;       /* HOST_VISIBILITY requests only */
    uint64_t  hit_entity;    /* owner of the blocking collider, 0 = unknown */
    ages_vec3 seen_location; /* HOST_VISIBILITY only */
    float     strength;      /* HOST_VISIBILITY only, 0 = default (1) */
} ages_envq_los_result;
AGES_ASSERT_SIZE(ages_envq_los_result, 32);

/* Perception output: an update or a forget, or one row of listener_known. */
#define AGES_ENVQ_PERCEPT_UPDATED   1 /* stimulus stored or changed (5.9 OnTargetPerceptionUpdated) */
#define AGES_ENVQ_PERCEPT_FORGOTTEN 2 /* the listener forgot the entity (5.9 OnTargetPerceptionForgotten) */
#define AGES_ENVQ_PERCEPT_KNOWN     3 /* listener_known row */
#define AGES_ENVQ_STIM_SENSED   1u /* successfully sensed (5.9 WasSuccessfullySensed) */
#define AGES_ENVQ_STIM_EXPIRED  2u /* older than the sense's max age */
#define AGES_ENVQ_STIM_HOSTILE  4u /* the listener's team is hostile to the entity's */
#define AGES_ENVQ_STIM_FRIENDLY 8u
#define AGES_ENVQ_STIM_DOMINANT 16u /* stimulus of the listener's dominant sense */

typedef struct ages_envq_perception_event {
    int32_t   kind;      /* AGES_ENVQ_PERCEPT_* */
    int32_t   sense;     /* AGES_ENVQ_SENSE_* (FORGOTTEN: -1) */
    ages_envq_listener listener;
    uint64_t  entity;    /* the perceived entity */
    ages_vec3 stimulus_location;
    float     strength;
    ages_vec3 receiver_location;
    float     age;       /* seconds since sensed (aging granularity: perception_aging_rate) */
    uint32_t  tag;
    uint32_t  flags;     /* AGES_ENVQ_STIM_* */
    uint64_t  listener_user;
} ages_envq_perception_event;
AGES_ASSERT_SIZE(ages_envq_perception_event, 72);

/* ---- function table ------------------------------------------------------- */
typedef struct ages_envq_api {
    uint32_t size; uint32_t version; /* sizeof(ages_envq_api), AGES_ENVQ_API_MINOR */

    /* MAIN */
    ages_result (AGES_CALL *world_create)(ages_plugin_ctx* ctx, const ages_envq_world_desc* desc, ages_envq_world* out_world);
    /* MAIN: frees its queries and listeners. */
    ages_result (AGES_CALL *world_destroy)(ages_plugin_ctx* ctx, ages_envq_world world);
    /* MAIN: adds tag hierarchy nodes to the world, all or nothing (a parent may
     * come later in the same call). AGES_ERR_INVALID_ARG on id 0, a different
     * parent for a known id, or a cycle. Saved in the state blob. */
    ages_result (AGES_CALL *tags_define)(ages_plugin_ctx* ctx, ages_envq_world world, const ages_envq_tag_def* defs, uint32_t count);
    /* MAIN: replaces the world's attitude overrides. */
    ages_result (AGES_CALL *attitudes_set)(ages_plugin_ctx* ctx, ages_envq_world world, const ages_envq_attitude* overrides, uint32_t count);

    /* MAIN: add or replace. */
    ages_result (AGES_CALL *entities_upsert)(ages_plugin_ctx* ctx, ages_envq_world world, const ages_envq_entity_desc* entities, uint32_t count);
    /* MAIN: unknown ids are skipped. Running queries whose querier is removed end
     * OWNER_LOST; listeners forget the entity (FORGOTTEN events); entity items
     * already generated keep their stored pose. */
    ages_result (AGES_CALL *entities_remove)(ages_plugin_ctx* ctx, ages_envq_world world, const uint64_t* ids, uint32_t count);
    /* MAIN: unknown ids are skipped; returns the first error. */
    ages_result (AGES_CALL *entities_set_motion)(ages_plugin_ctx* ctx, ages_envq_world world, const ages_envq_entity_motion* motion, uint32_t count);

    /* MAIN: `desc` is a const ages_envq_template_desc* (ages_envq_defs.h),
     * validated and copied. Templates belong to the context (the host registers
     * them again before state_load). Registering an existing id replaces it and
     * aborts the queries running it. */
    ages_result (AGES_CALL *template_register)(ages_plugin_ctx* ctx, uint64_t template_id, const void* desc);
    /* MAIN: aborts the queries running it. */
    ages_result (AGES_CALL *template_unregister)(ages_plugin_ctx* ctx, uint64_t template_id);
    /* READ */
    ages_result (AGES_CALL *template_info)(ages_plugin_ctx* ctx, uint64_t template_id, ages_envq_template_info* out_info);

    /* MAIN: starts a query (status PROCESSING). Contexts and params are copied
     * now (5.9 reads contexts at first use). Item storage is reserved here from
     * the template's generator bounds, so steps never allocate. */
    ages_result (AGES_CALL *query_run)(ages_plugin_ctx* ctx, ages_envq_world world, const ages_envq_run_desc* desc, ages_envq_query* out_query);
    /* MAIN: status ABORTED (an ABORTED event follows at the next frame end). */
    ages_result (AGES_CALL *query_abort)(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_query query);
    /* MAIN: frees the instance in any status; the handle becomes stale. */
    ages_result (AGES_CALL *query_release)(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_query query);

    /* MAIN: picks this frame's slots (running queries in id order, up to
     * max_queries_per_frame, rotating the start each frame). */
    ages_result (AGES_CALL *query_frame_begin)(ages_plugin_ctx* ctx, ages_envq_world world, uint32_t* out_slot_count);
    /* READ: the query in each slot of the current frame. */
    ages_result (AGES_CALL *query_frame_slots)(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_query* out_queries,
                                               uint32_t capacity, uint32_t* out_count);
    /* RANGE over slots [begin, end): consume the previous round's results, run
     * generators and tests as far as the budget and the host requests allow,
     * write new requests. Never allocates, never calls back. */
    ages_result (AGES_CALL *query_step_range)(ages_plugin_ctx* ctx, const ages_envq_step_packet* packet, uint32_t begin, uint32_t end);
    /* MAIN: ends the frame; finished queries become events. */
    ages_result (AGES_CALL *query_frame_end)(ages_plugin_ctx* ctx, ages_envq_world world, uint32_t* out_finished);
    /* MAIN: moves up to `capacity` oldest events; call again until *out_count < capacity. */
    ages_result (AGES_CALL *query_events_drain)(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_query_event* out_events,
                                                uint32_t capacity, uint32_t* out_count);
    /* READ: the caller sets out_info->size and version. */
    ages_result (AGES_CALL *query_info)(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_query query, ages_envq_query_info* out_info);
    /* READ: results best first. AGES_ERR_STATE while PROCESSING;
     * AGES_ERR_BUFFER_TOO_SMALL sets *out_count to the number needed. */
    ages_result (AGES_CALL *query_results)(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_query query,
                                           ages_envq_result_item* out_items, uint32_t capacity, uint32_t* out_count);
    /* READ (AGES_ENVQ_RUN_DEBUG): the tests of the result option in run order,
     * as template test indices. AGES_ERR_STATE without the debug flag. */
    ages_result (AGES_CALL *query_debug_tests)(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_query query,
                                               uint32_t* out_test_indices, uint32_t capacity, uint32_t* out_count);
    /* READ (AGES_ENVQ_RUN_DEBUG): every generated item of the result option in
     * generation order, and for item i, test t: the raw value at
     * values[(i * test_count + t) * 2] and the weighted score at + 1
     * (5.9 TestResults / TestWeightedScores; raw -FLT_MAX = skipped).
     * value_capacity is in floats. */
    ages_result (AGES_CALL *query_debug_items)(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_query query,
                                               ages_envq_debug_item* out_items, uint32_t item_capacity,
                                               float* out_values, uint64_t value_capacity, uint32_t* out_count);

    /* MAIN */
    ages_result (AGES_CALL *listener_create)(ages_plugin_ctx* ctx, ages_envq_world world, const ages_envq_listener_desc* desc,
                                             ages_envq_listener* out_listener);
    /* MAIN: drops its memory without FORGOTTEN events. */
    ages_result (AGES_CALL *listener_destroy)(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_listener listener);
    /* MAIN: new team and, unless null, a new const ages_envq_listener_config*
     * (5.9 OnListenerConfigUpdated: sight queries are rebuilt). */
    ages_result (AGES_CALL *listener_configure)(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_listener listener,
                                                uint32_t team, const void* config);
    /* MAIN: stale handles are skipped; returns the first error. */
    ages_result (AGES_CALL *listeners_set_view)(ages_plugin_ctx* ctx, ages_envq_world world, const ages_envq_listener_view* views, uint32_t count);
    /* MAIN: forget one entity, or every entity when entity is 0 (FORGOTTEN events). */
    ages_result (AGES_CALL *listener_forget)(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_listener listener, uint64_t entity);
    /* READ: one KNOWN row per (entity, sense) the listener remembers, by entity
     * id then sense. AGES_ERR_BUFFER_TOO_SMALL sets *out_count to the number needed. */
    ages_result (AGES_CALL *listener_known)(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_listener listener,
                                            ages_envq_perception_event* out_rows, uint32_t capacity, uint32_t* out_count);
    /* MAIN: queued for the next perception update. */
    ages_result (AGES_CALL *sense_events_push)(ages_plugin_ctx* ctx, ages_envq_world world, const ages_envq_sense_event* events, uint32_t count);
    /* MAIN: advances perception time by dt (ages stimuli, runs the event senses,
     * picks sight checks by priority within max_los_per_update) and writes the
     * line-of-sight requests. AGES_ERR_BUFFER_TOO_SMALL if capacity <
     * max_los_per_update (nothing changes). */
    ages_result (AGES_CALL *perception_update_begin)(ages_plugin_ctx* ctx, ages_envq_world world, float dt,
                                                     ages_envq_los_request* out_requests, uint32_t capacity, uint32_t* out_count);
    /* MAIN: results[i] answers request i of the last begin; count must equal its
     * out_count, or be 0 to drop the checks (they keep their priority). Applies
     * sight, delivers delayed stimuli, processes every listener's stimuli. */
    ages_result (AGES_CALL *perception_update_end)(ages_plugin_ctx* ctx, ages_envq_world world,
                                                   const ages_envq_los_result* results, uint32_t count);
    /* MAIN: moves up to `capacity` oldest events; call again until *out_count < capacity. */
    ages_result (AGES_CALL *perception_events_drain)(ages_plugin_ctx* ctx, ages_envq_world world, ages_envq_perception_event* out_events,
                                                     uint32_t capacity, uint32_t* out_count);
} ages_envq_api;
AGES_ASSERT_SIZE(ages_envq_api, 8 + 32 * 8);

AGES_END_C

#endif /* AGES_ENVQ_H */
