/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_ability.h - the ability system: attributes, effects, tags, abilities,
 * cues and (milestone 2) prediction keys. System name "ability".
 *
 * Lead-owned contract (docs/systems/ability/DESIGN.md). Our own code (AGES
 * licence). Change only via the lead; after the first commit, append only.
 *
 * Related headers:
 *   ages_tags.h                    tag ids and inline tag sets (own)
 *   ages_ability_calc.h            calc programs: custom magnitudes, executions,
 *                                  meta-attribute rules, can-apply checks (own)
 *   ages/epic/ages_ability_defs.h  cooked effect and ability definitions and every
 *                                  policy value taken from the original (derived,
 *                                  Unreal Engine EULA only)
 *   ages/epic/ages_tags_defs.h     dictionary, query and cue-route blobs (derived)
 *
 * Model in one paragraph. A context holds registered assets (tags, attribute
 * schemas, curve tables, effect/ability definitions, calc programs, cue routes)
 * shared by its worlds. A world holds actors. An actor has one attribute schema
 * (SoA base/current values), a tag count container, active effects, granted
 * abilities and live activations. Effects modify attributes through per-
 * attribute aggregators, grant tags, gate on tags, stack, tick periods and
 * expire. Abilities check tags, cost and cooldown, apply effects, and end. The
 * library emits events (attribute/tag changes, effect lifecycle, cues, ability
 * lifecycle) that the host consumes after each MAIN call or frame.
 *
 * Frame pattern (docs/ARCHITECTURE.md section 4):
 *   frame_begin(dt)            MAIN   applies queued inputs, sizes the jobs
 *   frame_advance_range(b, e)  RANGE  per-actor timers, periods, expiry,
 *                                     inhibition, attribute recompute; writes
 *                                     only to the actors [b, e) it owns
 *   frame_end()                MAIN   merges per-actor output in actor-id order,
 *                                     runs cross-actor and deferred work
 *   events_get / events_consume       host drains events
 * Immediate MAIN calls (apply effect, activate, ...) take effect at once and
 * append their events to the same queue.
 *
 * Batch items (arrays passed as pointer + count) are fixed layouts versioned by
 * the API minor: a new field means a new struct and a new function. Descriptor
 * and info structs start with size/version and are extended by appending.
 *
 * Determinism: all maths in the library, iteration in id order, integer
 * powers for compound stacking, world RNG xoshiro128** seeded by the host.
 * Two worlds fed the same calls produce bit-identical state blobs.
 */
#ifndef AGES_ABILITY_H
#define AGES_ABILITY_H

#include "ages_plugin.h"
#include "ages_tags.h"

AGES_BEGIN_C

#define AGES_ABILITY_API_MAJOR 1u
#define AGES_ABILITY_API_MINOR 0u
#define AGES_ABILITY_STATE_SCHEMA 1u

AGES_DEFINE_HANDLE(ages_ab_world);
AGES_DEFINE_HANDLE(ages_ab_actor);
AGES_DEFINE_HANDLE(ages_ab_effect);      /* an active effect on one actor */
AGES_DEFINE_HANDLE(ages_ab_grant);       /* a granted ability (ability spec) */
AGES_DEFINE_HANDLE(ages_ab_activation);  /* one live activation of a grant */

/* ---- prediction keys (milestone 2; zero everywhere until then) ----------- */
/* current: the key; base: the key it depends on (0 = none). Keys are int16 and
 * wrap within [1, 32767], so they are only compared for equality. */
#define AGES_AB_PKEY_SERVER_INITIATED 1u
typedef struct ages_ab_pkey {
    int16_t  current;
    int16_t  base;
    uint16_t flags;   /* AGES_AB_PKEY_* */
    uint16_t _pad0;
} ages_ab_pkey;
AGES_ASSERT_SIZE(ages_ab_pkey, 8);

/* ---- assets ---------------------------------------------------------------
 * Every asset is one little-endian blob that starts with ages_ab_asset_header.
 * The host chooses ids (any non-zero u64, unique per context; an editor binding
 * can use a hash of its asset GUID) and registers assets before use and again after a
 * hot swap (docs/ARCHITECTURE.md section 3, step 4). The library copies blobs.
 * Cross references are by id and resolve in assets_link. Offsets in spans are
 * bytes from the start of the asset; counts are elements. */
#define AGES_AB_ASSET_MAGIC AGES_FOURCC('A','G','A','A')
#define AGES_AB_ASSET_TAGS       1  /* header + AGTD dictionary blob (ages_tags_defs.h) */
#define AGES_AB_ASSET_SCHEMA     2  /* ages_ab_schema */
#define AGES_AB_ASSET_CURVES     3  /* ages_ab_curve_table */
#define AGES_AB_ASSET_EFFECT     4  /* ages_ab_effect_def (ages_ability_defs.h) */
#define AGES_AB_ASSET_ABILITY    5  /* ages_ab_ability_def (ages_ability_defs.h) */
#define AGES_AB_ASSET_CALC       6  /* ages_ab_calc_program (ages_ability_calc.h) */
#define AGES_AB_ASSET_CUE_ROUTES 7  /* header + AGCR blob (ages_tags_defs.h) */

typedef struct ages_ab_asset_header {
    uint32_t magic;       /* AGES_AB_ASSET_MAGIC */
    int32_t  kind;        /* AGES_AB_ASSET_* */
    uint32_t version;     /* layout version of that kind */
    uint32_t flags;       /* reserved, 0 */
    uint64_t id;          /* host-chosen, non-zero */
    uint64_t total_size;  /* bytes, header included */
} ages_ab_asset_header;
AGES_ASSERT_SIZE(ages_ab_asset_header, 32);

typedef struct ages_ab_span {
    uint32_t offset;      /* bytes from the asset start; 4-byte aligned (8 for 8-byte elements) */
    uint32_t count;       /* elements; for blob spans, bytes */
} ages_ab_span;
AGES_ASSERT_SIZE(ages_ab_span, 8);

/* value * curve(row, level). curve_row 0 = constant value. Rows are found
 * across every registered curve table; a row id defined twice fails the link. */
typedef struct ages_ab_scalable {
    float    value;
    uint32_t curve_row;   /* ages_name_id of the row name, or 0 */
} ages_ab_scalable;
AGES_ASSERT_SIZE(ages_ab_scalable, 8);

/* Curve tables (own format). Cubic Hermite like an engine animation curve with
 * unweighted tangents: on [k0, k1], dt = k1.time - k0.time,
 * m0 = k0.out_tangent * dt, m1 = k1.in_tangent * dt; an infinite tangent on
 * either side makes the segment hold k0.value. Outside the keys: clamp.
 * Weighted tangents are resampled by the importer. */
#define AGES_AB_CURVES_VERSION 1u
typedef struct ages_ab_curve_key {
    float    time;
    float    value;
    float    in_tangent;
    float    out_tangent;
} ages_ab_curve_key;
AGES_ASSERT_SIZE(ages_ab_curve_key, 16);
typedef struct ages_ab_curve_row {
    uint32_t row_id;      /* ages_name_id(row name), non-zero */
    uint32_t key_begin;   /* into keys */
    uint32_t key_count;   /* >= 1, times strictly increasing */
    uint32_t flags;       /* reserved, 0 */
} ages_ab_curve_row;
AGES_ASSERT_SIZE(ages_ab_curve_row, 16);
typedef struct ages_ab_curve_table {
    ages_ab_asset_header header;  /* kind CURVES */
    ages_ab_span rows;            /* ages_ab_curve_row[], sorted by row_id */
    ages_ab_span keys;            /* ages_ab_curve_key[] */
} ages_ab_curve_table;
AGES_ASSERT_SIZE(ages_ab_curve_table, 48);

/* Attribute schemas (own format). Replaces an attribute-set class: the
 * attributes an actor has, their defaults and clamps, and meta-attribute rules
 * that stand in for game code in pre/post-execute hooks. */
#define AGES_AB_SCHEMA_VERSION 1u
/* ages_ab_attr_def.flags */
#define AGES_AB_ATTR_REPLICATED 1u   /* sent to every peer (milestone 2) */
#define AGES_AB_ATTR_OWNER_ONLY 2u   /* sent to the owning client only */
#define AGES_AB_ATTR_META       4u   /* transient: executions write it, meta rules consume it, it resets to 0 */
/* bound kinds */
#define AGES_AB_BOUND_NONE      0
#define AGES_AB_BOUND_CONST     1
#define AGES_AB_BOUND_ATTRIBUTE 2    /* current value of another attribute of the same actor */
typedef struct ages_ab_attr_def {
    uint32_t id;                     /* ages_name_id("Health"); unique within the schema */
    uint32_t flags;                  /* AGES_AB_ATTR_* */
    ages_ab_scalable default_value;  /* evaluated at the actor's level on create */
    int32_t  min_kind;               /* AGES_AB_BOUND_* */
    uint32_t min_attribute;
    float    min_value;
    int32_t  max_kind;
    uint32_t max_attribute;
    float    max_value;
} ages_ab_attr_def;
AGES_ASSERT_SIZE(ages_ab_attr_def, 40);
/* When an execution changes the base of a meta attribute: if calc is non-zero,
 * run that program (input slot META = the meta value; its OUT_MOD writes go to
 * base values); else target.base += scale * meta. Then meta = 0. Rules for one
 * meta attribute run in order. */
typedef struct ages_ab_meta_rule {
    uint32_t meta_attribute;
    uint32_t target_attribute;       /* 0 when calc is used */
    float    scale;
    uint32_t flags;                  /* reserved, 0 */
    uint64_t calc;                   /* AGES_AB_ASSET_CALC id or 0 */
} ages_ab_meta_rule;
AGES_ASSERT_SIZE(ages_ab_meta_rule, 24);
typedef struct ages_ab_schema {
    ages_ab_asset_header header;     /* kind SCHEMA */
    ages_ab_span attributes;         /* ages_ab_attr_def[]; order = SoA column order */
    ages_ab_span meta_rules;         /* ages_ab_meta_rule[] */
} ages_ab_schema;
AGES_ASSERT_SIZE(ages_ab_schema, 48);

/* assets_link flags */
#define AGES_AB_LINK_REFRESH_LIVE 1u /* re-evaluate live effects and grants against changed assets (editor tuning) */

/* ---- worlds and actors ---------------------------------------------------- */
#define AGES_AB_NET_STANDALONE 0
#define AGES_AB_NET_SERVER     1     /* authority; may also have local autonomous actors (listen server) */
#define AGES_AB_NET_CLIENT     2

/* ages_ab_world_desc.flags */
#define AGES_AB_WORLD_EVENTS_ALL_ATTRIBUTES 1u /* emit ATTRIBUTE_CHANGED for every attribute, not only watched ones */
#define AGES_AB_WORLD_EVENTS_ALL_TAGS       2u /* emit TAG_CHANGED for every tag, not only watched ones */

typedef struct ages_ab_world_desc {
    uint32_t size; uint32_t version;  /* AGES_AB_WORLD_DESC_VERSION */
    int32_t  net_mode;                /* AGES_AB_NET_* */
    uint32_t flags;                   /* AGES_AB_WORLD_* */
    uint32_t max_actors_hint;         /* reserve; not a limit */
    uint32_t max_period_catchup;      /* periodic executions per effect per frame; 0 = default 8 */
    uint64_t seed;                    /* world RNG (chance to apply, calc RAND) */
} ages_ab_world_desc;
#define AGES_AB_WORLD_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_ab_world_desc, 32);

#define AGES_AB_ROLE_AUTHORITY  0    /* standalone and server actors */
#define AGES_AB_ROLE_AUTONOMOUS 1    /* client actor controlled here: predicts */
#define AGES_AB_ROLE_SIMULATED  2    /* client proxy: replicated state only */

typedef struct ages_ab_actor_desc {
    uint64_t schema;                  /* AGES_AB_ASSET_SCHEMA id */
    uint64_t user;                    /* host value echoed in events (e.g. an object's instance id) */
    uint64_t net_id;                  /* host-assigned id shared by all peers; 0 standalone */
    uint64_t owner_peer;              /* server: the peer allowed to drive this actor; 0 = none */
    float    level;                   /* evaluates attribute defaults */
    int32_t  net_role;                /* AGES_AB_ROLE_* */
    uint32_t flags;                   /* reserved, 0 */
    uint32_t _pad0;
    ages_tag_set initial_tags;        /* loose tags, count 1 each */
} ages_ab_actor_desc;
AGES_ASSERT_SIZE(ages_ab_actor_desc, 80);

typedef struct ages_ab_actor_info {
    uint32_t size; uint32_t version;  /* AGES_AB_ACTOR_INFO_VERSION */
    uint64_t schema;
    uint64_t user;
    uint64_t net_id;
    float    level;
    int32_t  net_role;
    uint32_t attribute_count;
    uint32_t effect_count;
    uint32_t grant_count;
    uint32_t activation_count;
} ages_ab_actor_info;
#define AGES_AB_ACTOR_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_ab_actor_info, 56);

/* ---- attributes ------------------------------------------------------------ */
typedef struct ages_ab_attr_ref {
    ages_ab_actor actor;
    uint32_t attribute;
    uint32_t _pad0;
} ages_ab_attr_ref;
AGES_ASSERT_SIZE(ages_ab_attr_ref, 16);
typedef struct ages_ab_attr_write {
    ages_ab_actor actor;
    uint32_t attribute;
    float    value;
} ages_ab_attr_write;
AGES_ASSERT_SIZE(ages_ab_attr_write, 16);

/* One aggregator entry, for debuggers. */
typedef struct ages_ab_mod_info {
    ages_ab_effect effect;            /* null for a mod not owned by an effect */
    int32_t  op;                      /* AGES_AB_MOD_* (ages_ability_defs.h) */
    int32_t  channel;
    float    magnitude;               /* stack-adjusted */
    int32_t  qualifies;               /* passes its tag requirements right now */
} ages_ab_mod_info;
AGES_ASSERT_SIZE(ages_ab_mod_info, 24);

/* ---- tags on actors -------------------------------------------------------- */
typedef struct ages_ab_tag_delta {
    ages_ab_actor actor;
    uint32_t tag;
    int32_t  delta;                   /* loose tag count change; counts clamp at 0 */
} ages_ab_tag_delta;
AGES_ASSERT_SIZE(ages_ab_tag_delta, 16);

/* tags_read flags */
#define AGES_AB_TAGS_EXPLICIT     0u /* tags with a direct count */
#define AGES_AB_TAGS_WITH_PARENTS 1u /* plus every parent (what matching sees) */

/* Opt-in change events, so 10k actors do not flood the queue. */
#define AGES_AB_WATCH_ATTRIBUTE      0
#define AGES_AB_WATCH_TAG            1
#define AGES_AB_WATCH_ALL_ATTRIBUTES 2
#define AGES_AB_WATCH_ALL_TAGS       3
typedef struct ages_ab_watch {
    ages_ab_actor actor;
    int32_t  kind;                    /* AGES_AB_WATCH_* */
    uint32_t key;                     /* attribute id or tag id */
    int32_t  enable;                  /* 1 on, 0 off (watches are counted) */
    uint32_t _pad0;
} ages_ab_watch;
AGES_ASSERT_SIZE(ages_ab_watch, 24);

/* ---- effects ----------------------------------------------------------------- */
/* ages_ab_effect_spec.flags */
#define AGES_AB_SPEC_HAS_ORIGIN 1u
#define AGES_AB_SPEC_HAS_NORMAL 2u

/* A request to apply one effect: the outgoing spec plus its context. */
typedef struct ages_ab_effect_spec {
    uint64_t def;                     /* AGES_AB_ASSET_EFFECT id */
    ages_ab_actor target;
    ages_ab_actor source;             /* instigator; may be null (source captures read 0) */
    uint64_t causer;                  /* host value (effect causer), echoed to cues */
    uint64_t source_object;           /* host value, echoed to cues */
    uint64_t ability_def;             /* set by the library when applied from an activation */
    ages_ab_activation activation;    /* optional: supplies ability level and prediction key */
    float    level;
    float    ability_level;
    int32_t  stack_count;             /* stacks to apply; 0 = 1 */
    uint32_t flags;                   /* AGES_AB_SPEC_* */
    ages_ab_pkey pkey;                /* zero unless predicting (normally taken from activation) */
    ages_vec3 origin;
    ages_vec3 normal;
    uint32_t sbc_count;               /* set-by-caller magnitudes, keyed by tag id */
    uint32_t sbc_tags[4];
    float    sbc_values[4];
    uint32_t _pad0;
    ages_tag_set dynamic_asset_tags;  /* added to the definition's asset tags */
    ages_tag_set dynamic_granted_tags;/* added to the definition's granted tags */
} ages_ab_effect_spec;
AGES_ASSERT_SIZE(ages_ab_effect_spec, 208);

/* ages_ab_apply_result.result (>= 0 applied, < 0 not applied) */
#define AGES_AB_APPLY_NEW               0  /* new active effect; `effect` is its handle */
#define AGES_AB_APPLY_STACKED           1  /* stacked onto `effect` */
#define AGES_AB_APPLY_EXECUTED          2  /* instant: executed; no handle (predicted: temporary handle) */
#define AGES_AB_APPLY_BLOCKED_IMMUNITY -1
#define AGES_AB_APPLY_BLOCKED_TAGS     -2  /* application tag requirements */
#define AGES_AB_APPLY_BLOCKED_CHANCE   -3
#define AGES_AB_APPLY_BLOCKED_CUSTOM   -4  /* a can-apply calc program said no */
#define AGES_AB_APPLY_BLOCKED_OVERFLOW -5  /* stack limit with deny-overflow */
#define AGES_AB_APPLY_INVALID          -6  /* unknown definition, or an attribute the target lacks */
#define AGES_AB_APPLY_NOT_AUTHORITY    -7  /* client without a prediction key */
typedef struct ages_ab_apply_result {
    ages_ab_effect effect;
    int32_t  result;                  /* AGES_AB_APPLY_* */
    int32_t  stack_count;             /* after the call */
} ages_ab_apply_result;
AGES_ASSERT_SIZE(ages_ab_apply_result, 16);

typedef struct ages_ab_effect_remove {
    ages_ab_effect effect;
    int32_t  stacks;                  /* -1 = all */
    uint32_t _pad0;
} ages_ab_effect_remove;
AGES_ASSERT_SIZE(ages_ab_effect_remove, 16);

/* Runtime effect filter: every non-empty field must match. Assets use the full
 * effect query (ages_ability_defs.h); hosts use this. */
typedef struct ages_ab_effect_filter {
    uint64_t def;                     /* 0 = any */
    ages_ab_actor source;             /* null = any */
    uint32_t modifying_attribute;     /* 0 = any */
    uint32_t flags;                   /* reserved, 0 */
    ages_tag_set any_effect_tags;     /* asset tags (with parents) have any of these */
    ages_tag_set any_owning_tags;     /* granted tags (with parents) have any of these */
} ages_ab_effect_filter;
AGES_ASSERT_SIZE(ages_ab_effect_filter, 88);

/* ages_ab_effect_info.flags */
#define AGES_AB_EFFECT_PREDICTED 1u
#define AGES_AB_EFFECT_INHIBITED 2u
typedef struct ages_ab_effect_info {
    uint32_t size; uint32_t version;  /* AGES_AB_EFFECT_INFO_VERSION */
    uint64_t def;
    ages_ab_actor target;
    ages_ab_actor source;
    float    level;
    int32_t  stack_count;
    float    duration;                /* -1 infinite */
    float    time_remaining;          /* -1 infinite */
    float    period;                  /* 0 not periodic */
    float    period_remaining;
    uint32_t flags;                   /* AGES_AB_EFFECT_* */
    uint32_t modifier_count;
    ages_ab_pkey pkey;
    uint64_t start_seq;               /* world frame counter when applied */
} ages_ab_effect_info;
#define AGES_AB_EFFECT_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_ab_effect_info, 80);

/* ---- abilities -------------------------------------------------------------- */
/* ages_ab_grant_desc.flags */
#define AGES_AB_GRANT_ACTIVATE_ONCE 1u /* activate now; remove the grant when it ends */
typedef struct ages_ab_grant_desc {
    ages_ab_actor actor;
    uint64_t def;                     /* AGES_AB_ASSET_ABILITY id */
    uint64_t source_object;           /* host value */
    float    level;
    int32_t  input_id;                /* -1 none */
    uint32_t flags;                   /* AGES_AB_GRANT_* */
    uint32_t _pad0;
    ages_tag_set dynamic_tags;        /* added to the ability's asset tags for this grant */
} ages_ab_grant_desc;
AGES_ASSERT_SIZE(ages_ab_grant_desc, 72);

/* abilities_remove flags */
#define AGES_AB_REMOVE_ON_END 1u /* let live activations finish first (default: cancel them) */

typedef struct ages_ab_grant_info {
    uint32_t size; uint32_t version;  /* AGES_AB_GRANT_INFO_VERSION */
    uint64_t def;
    ages_ab_actor actor;
    float    level;
    int32_t  input_id;
    int32_t  active_count;
    uint32_t flags;                   /* AGES_AB_GRANT_* plus AGES_AB_GRANT_PENDING_REMOVE */
    uint64_t net_id;                  /* server grant id on every peer (milestone 2) */
} ages_ab_grant_info;
#define AGES_AB_GRANT_PENDING_REMOVE 0x100u
#define AGES_AB_GRANT_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_ab_grant_info, 48);

#define AGES_AB_ACTIVATE_BY_GRANT 0
#define AGES_AB_ACTIVATE_BY_DEF   1   /* first grant of def on actor */
#define AGES_AB_ACTIVATE_BY_TAGS  2   /* every grant whose asset tags have all of `tags` */
/* ages_ab_activate_req.flags */
#define AGES_AB_ACTIVATE_NO_REMOTE 1u /* client: do not ask the server (local only) */
typedef struct ages_ab_activate_req {
    int32_t  mode;                    /* AGES_AB_ACTIVATE_* */
    uint32_t flags;
    ages_ab_actor actor;
    ages_ab_grant grant;
    uint64_t def;
    ages_tag_set tags;
} ages_ab_activate_req;
AGES_ASSERT_SIZE(ages_ab_activate_req, 64);

/* ages_ab_activate_result.result and commit results (>= 0 success) */
#define AGES_AB_ACT_OK                  0
#define AGES_AB_ACT_PENDING_SERVER      1  /* client, not predicted: asked the server */
#define AGES_AB_ACT_PENDING_CLIENT      2  /* server, local-only or predicted ability of a remote owner: asked that client */
#define AGES_AB_ACT_FAILED_INVALID     -1  /* no such grant/def, or removed */
#define AGES_AB_ACT_FAILED_NET_POLICY  -2  /* net execution or security policy forbids it here */
#define AGES_AB_ACT_FAILED_COOLDOWN    -3
#define AGES_AB_ACT_FAILED_COST        -4
#define AGES_AB_ACT_FAILED_TAGS        -5  /* see fail_tag */
#define AGES_AB_ACT_FAILED_ACTIVE      -6  /* already active and not retriggerable */
#define AGES_AB_ACT_FAILED_INHIBITED   -7  /* user activation inhibited on this actor */
#define AGES_AB_ACT_FAILED_REJECTED    -8  /* server rejected a prediction (events only) */
typedef struct ages_ab_activate_result {
    ages_ab_activation activation;    /* first activation started */
    int32_t  result;                  /* AGES_AB_ACT_* */
    uint32_t fail_tag;                /* the blocking or missing tag, or AGES_TAG_NONE */
    ages_ab_pkey pkey;
    uint32_t activated_count;         /* BY_TAGS may start several */
    uint32_t _pad0;
} ages_ab_activate_result;
AGES_ASSERT_SIZE(ages_ab_activate_result, 32);

/* abilities_commit flags */
#define AGES_AB_COMMIT_COST       1u
#define AGES_AB_COMMIT_COOLDOWN   2u
#define AGES_AB_COMMIT_CHECK_ONLY 4u
#define AGES_AB_COMMIT_ALL        3u
/* abilities_end flags */
#define AGES_AB_END_CANCELLED     1u

typedef struct ages_ab_cancel_req {
    ages_ab_actor actor;
    ages_ab_activation ignore;        /* null = none */
    ages_tag_set with_tags;           /* empty = every ability */
    ages_tag_set without_tags;
} ages_ab_cancel_req;
AGES_ASSERT_SIZE(ages_ab_cancel_req, 80);

typedef struct ages_ab_can_activate {
    int32_t  result;                  /* AGES_AB_ACT_OK or AGES_AB_ACT_FAILED_* */
    uint32_t fail_tag;
    float    cooldown_remaining;      /* 0 if none */
    float    cooldown_duration;
} ages_ab_can_activate;
AGES_ASSERT_SIZE(ages_ab_can_activate, 16);

/* ages_ab_activation_info.flags */
#define AGES_AB_ACTIVATION_COMMITTED_COST     1u
#define AGES_AB_ACTIVATION_COMMITTED_COOLDOWN 2u
#define AGES_AB_ACTIVATION_ENDING             4u
typedef struct ages_ab_activation_info {
    uint32_t size; uint32_t version;  /* AGES_AB_ACTIVATION_INFO_VERSION */
    ages_ab_grant grant;
    uint64_t def;
    ages_ab_actor actor;
    ages_ab_pkey pkey;
    int32_t  mode;                    /* AGES_AB_ACTMODE_* (ages_ability_defs.h) */
    uint32_t flags;                   /* AGES_AB_ACTIVATION_* */
    float    time_active;
    float    level;
} ages_ab_activation_info;
#define AGES_AB_ACTIVATION_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_ab_activation_info, 56);

typedef struct ages_ab_input {
    ages_ab_actor actor;
    int32_t  input_id;
    int32_t  pressed;                 /* 1 pressed, 0 released */
} ages_ab_input;
AGES_ASSERT_SIZE(ages_ab_input, 16);

/* Gameplay event: activates abilities with matching event triggers and is
 * echoed as a GAMEPLAY_EVENT event for host-side ability tasks. */
typedef struct ages_ab_gameplay_event {
    ages_ab_actor target;
    ages_ab_actor instigator;
    uint32_t tag;
    float    magnitude;
    uint64_t user;                    /* host payload (optional object, target data) */
    ages_tag_set instigator_tags;
    ages_tag_set target_tags;
    ages_vec3 origin;
    uint32_t flags;                   /* reserved, 0 */
} ages_ab_gameplay_event;
AGES_ASSERT_SIZE(ages_ab_gameplay_event, 112);

/* ---- cues ------------------------------------------------------------------- */
/* Direct (not effect-driven) cues. ADD is counted per actor and tag and emits
 * ON_ACTIVE + WHILE_ACTIVE; REMOVE emits REMOVED when the count reaches 0. */
#define AGES_AB_CUE_OP_ADD     0
#define AGES_AB_CUE_OP_EXECUTE 1
#define AGES_AB_CUE_OP_REMOVE  2
typedef struct ages_ab_cue_send {
    ages_ab_actor actor;
    ages_ab_actor instigator;
    uint64_t causer;
    uint32_t tag;                     /* under the cue root tag */
    int32_t  op;                      /* AGES_AB_CUE_OP_* */
    float    raw_magnitude;
    float    normalized_magnitude;
    ages_vec3 location;
    ages_vec3 normal;
    float    level;
    uint32_t flags;                   /* AGES_AB_SPEC_HAS_ORIGIN / HAS_NORMAL */
} ages_ab_cue_send;
AGES_ASSERT_SIZE(ages_ab_cue_send, 72);

/* ---- events out -------------------------------------------------------------
 * Fixed 128-byte records. Unused fields are 0. Fields per kind:
 *   ATTRIBUTE_CHANGED   actor, tag=attribute id, f0 new current, f1 old current,
 *                       f2 new base, handle=effect that caused it (or 0)
 *   TAG_CHANGED         actor, tag, i0 new count, i1 old count (with parents)
 *   EFFECT_APPLIED      actor=target, other=source, handle=effect, asset=def,
 *                       i0 stacks, f0 duration, f1 level, i1 1 if predicted
 *   EFFECT_REMOVED      actor, handle, asset, i0 1 if expired, 0 if removed,
 *                       i1 1 if prematurely (OnCompletePrematurely)
 *   EFFECT_STACK_CHANGED actor, handle, asset, i0 new stacks, i1 old stacks
 *   EFFECT_TIME_CHANGED actor, handle, f0 new duration, f1 new time remaining
 *   EFFECT_INHIBITION   actor, handle, i0 1 inhibited / 0 active
 *   EFFECT_EXECUTED     actor=target, other=source, asset=def, handle=effect
 *                       (0 for instant), i0 1 if periodic
 *   EFFECT_BLOCKED      actor=target, other=source, asset=def, i0 AGES_AB_APPLY_*,
 *                       handle=immunity effect that blocked it
 *   CUE                 actor, other=instigator, tag=cue tag, i0 cue event
 *                       (AGES_AB_CUE_* in ages_ability_defs.h), i1 handler index
 *                       from the cue routes asset (-1 none), handle=effect or 0,
 *                       asset=effect def, user=causer, f0 raw magnitude,
 *                       f1 normalized, f2 effect level, f3 ability level,
 *                       pos, normal, i2 1 if predicted
 *   ABILITY_GRANTED / ABILITY_REMOVED   actor, handle=grant, asset=def
 *   ABILITY_ACTIVATED   actor, handle=activation, handle2=grant, asset=def,
 *                       i0 AGES_AB_ACTMODE_*, tag=trigger event tag or 0,
 *                       f0 trigger magnitude, other=trigger instigator
 *   ABILITY_ENDED       actor, handle=activation, handle2=grant, asset, i0 1 if cancelled
 *   ABILITY_FAILED      actor, handle2=grant, asset, i0 AGES_AB_ACT_FAILED_*, tag=fail tag
 *   ABILITY_COMMITTED   actor, handle=activation, i0 AGES_AB_COMMIT_* done
 *   GAMEPLAY_EVENT      actor=target, other=instigator, tag, f0 magnitude, user, pos
 *   INPUT               actor, handle=activation, handle2=grant, i0 input id, i1 pressed
 *   PREDICTION          actor, handle=activation, i0 key current, i1 1 caught up / 0 rejected
 * seq is the event's index since world creation (wraps at 2^32). */
#define AGES_AB_EV_ATTRIBUTE_CHANGED     1
#define AGES_AB_EV_TAG_CHANGED           2
#define AGES_AB_EV_EFFECT_APPLIED        3
#define AGES_AB_EV_EFFECT_REMOVED        4
#define AGES_AB_EV_EFFECT_STACK_CHANGED  5
#define AGES_AB_EV_EFFECT_TIME_CHANGED   6
#define AGES_AB_EV_EFFECT_INHIBITION     7
#define AGES_AB_EV_EFFECT_EXECUTED       8
#define AGES_AB_EV_EFFECT_BLOCKED        9
#define AGES_AB_EV_CUE                  10
#define AGES_AB_EV_ABILITY_GRANTED      11
#define AGES_AB_EV_ABILITY_REMOVED      12
#define AGES_AB_EV_ABILITY_ACTIVATED    13
#define AGES_AB_EV_ABILITY_ENDED        14
#define AGES_AB_EV_ABILITY_FAILED       15
#define AGES_AB_EV_ABILITY_COMMITTED    16
#define AGES_AB_EV_GAMEPLAY_EVENT       17
#define AGES_AB_EV_INPUT                18
#define AGES_AB_EV_PREDICTION           19
typedef struct ages_ab_event {
    int32_t  kind;                    /* AGES_AB_EV_* */
    uint32_t flags;                   /* reserved, 0 */
    ages_ab_actor actor;
    ages_ab_actor other;
    uint64_t handle;
    uint64_t handle2;
    uint64_t asset;
    uint64_t user;                    /* event-specific, else the actor's user value */
    uint32_t tag;
    uint32_t tag2;
    int32_t  i0;
    int32_t  i1;
    int32_t  i2;
    int32_t  i3;
    float    f0;
    float    f1;
    float    f2;
    float    f3;
    ages_vec3 pos;
    ages_vec3 normal;
    uint32_t seq;
    uint32_t _pad0;
} ages_ab_event;
AGES_ASSERT_SIZE(ages_ab_event, 128);

/* ---- networking (milestone 2) ------------------------------------------------
 * The library never touches a socket. Messages go out through net_outbox_get
 * and arrive through net_receive; the host's netcode adapter carries them as
 * reliable ordered RPCs between the server and the owning client. Replicated
 * actor state travels as blobs from net_write_actor to net_read_actor. */
#define AGES_AB_MSG_TRY_ACTIVATE      1  /* client -> server: grant_net_id, pkey, tag/f0 trigger event */
#define AGES_AB_MSG_ACTIVATE_FAILED   2  /* server -> client: grant_net_id, pkey (reject) */
#define AGES_AB_MSG_ACTIVATE_OK       3  /* server -> client: grant_net_id, pkey; pkey2 server key if server-initiated */
#define AGES_AB_MSG_END               4  /* either way: grant_net_id, pkey */
#define AGES_AB_MSG_CANCEL            5  /* either way: grant_net_id, pkey */
#define AGES_AB_MSG_INPUT             6  /* client -> server: grant_net_id, pkey, i0 pressed */
#define AGES_AB_MSG_GENERIC           7  /* either way: grant_net_id, pkey, i0 AGES_AB_GENERIC_* (defs), user */
#define AGES_AB_MSG_KEY_ACK           8  /* server -> client: pkey caught up (also in actor state) */
#define AGES_AB_MSG_NEW_KEY           9  /* client -> server: pkey (dependent window), pkey2 its base */
#define AGES_AB_MSG_CLIENT_TRY_ACTIVATE 10 /* server -> client: grant_net_id, tag/f0 trigger event; the owner tries it */
typedef struct ages_ab_net_msg {
    int32_t  kind;                    /* AGES_AB_MSG_* */
    uint32_t flags;                   /* reserved, 0 */
    uint64_t actor_net_id;
    uint64_t grant_net_id;
    ages_ab_pkey pkey;
    ages_ab_pkey pkey2;
    uint32_t tag;
    int32_t  i0;
    float    f0;
    uint32_t _pad0;
    uint64_t user;
} ages_ab_net_msg;
AGES_ASSERT_SIZE(ages_ab_net_msg, 64);

#define AGES_AB_AUDIENCE_OWNER 0 /* autonomous client: full state for prediction */
#define AGES_AB_AUDIENCE_PROXY 1 /* everyone else: replicated attributes, tags, looping cues */

/* ---- native calc programs (ages_ability_calc.h) ---------------------------------
 * A NATIVE calc program is a host callback. Called on the main thread only,
 * inside MAIN calls (frame_end runs deferred ones). Must not call back into
 * the library. Returns AGES_OK, or a failure that counts as "no result" (logged).
 * purpose: AGES_AB_CALC_* (ages_ability_calc.h). */
#define AGES_AB_CALC_MAX_OUT_MODS 8u
typedef struct ages_ab_calc_args {
    uint32_t size; uint32_t version;   /* AGES_AB_CALC_ARGS_VERSION */
    int32_t  purpose;
    uint32_t flags;                    /* reserved, 0 */
    ages_ab_world world;
    ages_ab_actor source;
    ages_ab_actor target;
    uint64_t effect_def;
    ages_ab_effect effect;             /* null for instant effects */
    float    level;
    float    stack_count;
    float    ability_level;
    float    meta_value;
    const float*    captures;          /* one value per program capture, in order */
    const uint32_t* sbc_tags;
    const float*    sbc_values;
    const uint32_t* source_tags;       /* explicit + parents */
    const uint32_t* target_tags;
    uint32_t capture_count;
    uint32_t sbc_count;
    uint32_t source_tag_count;
    uint32_t target_tag_count;
} ages_ab_calc_args;
#define AGES_AB_CALC_ARGS_VERSION 1u
AGES_ASSERT_SIZE(ages_ab_calc_args, 128);

typedef struct ages_ab_calc_mod {
    uint32_t attribute;
    int32_t  op;                       /* AGES_AB_MOD_* */
    float    magnitude;
    uint32_t _pad0;
} ages_ab_calc_mod;
AGES_ASSERT_SIZE(ages_ab_calc_mod, 16);

typedef struct ages_ab_calc_result {
    float    value;
    uint32_t mod_count;                /* <= AGES_AB_CALC_MAX_OUT_MODS */
    ages_ab_calc_mod mods[8];         /* AGES_AB_CALC_MAX_OUT_MODS */
} ages_ab_calc_result;
AGES_ASSERT_SIZE(ages_ab_calc_result, 136);
typedef ages_result (AGES_CALL *ages_ab_calc_native_fn)(void* user, const ages_ab_calc_args* args, ages_ab_calc_result* out);

/* ---- function table ---------------------------------------------------------- */
typedef struct ages_ability_api {
    uint32_t size; uint32_t version;  /* version = AGES_ABILITY_API_MINOR */

    /* assets (context-wide, shared by worlds) */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);             /* MAIN; same id replaces (same kind) */
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, uint64_t asset_id);                                /* MAIN; AGES_ERR_STATE while live effects use it */
    ages_result (AGES_CALL *assets_link)(ages_plugin_ctx* ctx, uint32_t flags);                                       /* MAIN; resolves ids, validates; logs each problem */
    /* MAIN. Bind the callback of a NATIVE calc program (bind before assets_link; re-bind after a swap). */
    ages_result (AGES_CALL *calc_bind_native)(ages_plugin_ctx* ctx, uint64_t calc_id, ages_ab_calc_native_fn fn, void* user);

    /* worlds */
    ages_result (AGES_CALL *world_create)(ages_plugin_ctx* ctx, const ages_ab_world_desc* desc, ages_ab_world* out); /* MAIN */
    ages_result (AGES_CALL *world_destroy)(ages_plugin_ctx* ctx, ages_ab_world world);                               /* MAIN */

    /* actors */
    ages_result (AGES_CALL *actors_create)(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_actor_desc* descs,
                                           uint32_t count, ages_ab_actor* out_actors);                                  /* MAIN */
    ages_result (AGES_CALL *actors_destroy)(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_actor* actors, uint32_t count); /* MAIN */
    ages_result (AGES_CALL *actor_set_level)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor, float level, uint32_t reset_bases); /* MAIN */
    ages_result (AGES_CALL *actor_info)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor, ages_ab_actor_info* out); /* READ */

    /* attributes */
    ages_result (AGES_CALL *attributes_set_base)(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_attr_write* writes, uint32_t count); /* MAIN */
    /* READ. out_current / out_base: count floats each (either may be null). Missing attribute: NaN. */
    ages_result (AGES_CALL *attributes_read)(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_attr_ref* refs, uint32_t count,
                                             float* out_current, float* out_base);
    /* READ. One attribute over many actors (UI bars, crowd shading). */
    ages_result (AGES_CALL *attributes_read_column)(ages_plugin_ctx* ctx, ages_ab_world world, uint32_t attribute,
                                                    const ages_ab_actor* actors, uint32_t count, float* out_current, float* out_base);
    /* READ. Aggregator breakdown of one attribute; AGES_ERR_BUFFER_TOO_SMALL sets out_count. */
    ages_result (AGES_CALL *attribute_mods)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor, uint32_t attribute,
                                            ages_ab_mod_info* out, uint32_t capacity, uint32_t* out_count);

    /* tags */
    ages_result (AGES_CALL *tags_add_loose)(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_tag_delta* deltas, uint32_t count); /* MAIN */
    ages_result (AGES_CALL *tags_read)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor, uint32_t flags,
                                       uint32_t* out_ids, int32_t* out_counts, uint32_t capacity, uint32_t* out_count);  /* READ; out_counts may be null */
    ages_result (AGES_CALL *tags_count)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor, uint32_t tag, int32_t* out_count); /* READ; parents included */
    ages_result (AGES_CALL *tags_query)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor,
                                        const void* query_blob, uint64_t query_size, int32_t* out_match);                 /* READ; AGTQ blob */
    ages_result (AGES_CALL *watches_set)(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_watch* watches, uint32_t count); /* MAIN */

    /* effects */
    ages_result (AGES_CALL *effects_apply)(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_effect_spec* specs, uint32_t count,
                                           ages_ab_apply_result* out_results);                                          /* MAIN; in order */
    ages_result (AGES_CALL *effects_remove)(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_effect_remove* removes, uint32_t count); /* MAIN */
    ages_result (AGES_CALL *effects_remove_matching)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor,
                                                     const ages_ab_effect_filter* filter, int32_t stacks, uint32_t* out_removed); /* MAIN */
    ages_result (AGES_CALL *effect_set_level)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_effect effect, float level);      /* MAIN */
    ages_result (AGES_CALL *effect_set_inhibited)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_effect effect, int32_t inhibited); /* MAIN */
    ages_result (AGES_CALL *effect_shift_time)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_effect effect, float seconds);    /* MAIN; + extends */
    ages_result (AGES_CALL *effect_info)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_effect effect, ages_ab_effect_info* out); /* READ */
    ages_result (AGES_CALL *effects_list)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor, const ages_ab_effect_filter* filter,
                                          ages_ab_effect* out, uint32_t capacity, uint32_t* out_count);                  /* READ; filter may be null; application order */
    /* READ. Longest remaining time among matching effects (cooldown UI). -1 infinite, 0 none. */
    ages_result (AGES_CALL *effects_time_remaining)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor,
                                                    const ages_ab_effect_filter* filter, float* out_remaining, float* out_duration);

    /* abilities */
    ages_result (AGES_CALL *abilities_grant)(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_grant_desc* descs, uint32_t count,
                                             ages_ab_grant* out_grants);                                                 /* MAIN; server/standalone */
    ages_result (AGES_CALL *abilities_remove)(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_grant* grants, uint32_t count, uint32_t flags); /* MAIN */
    ages_result (AGES_CALL *ability_set_level)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_grant grant, float level);      /* MAIN */
    ages_result (AGES_CALL *grant_info)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_grant grant, ages_ab_grant_info* out);  /* READ */
    ages_result (AGES_CALL *grants_list)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor,
                                         ages_ab_grant* out, uint32_t capacity, uint32_t* out_count);                    /* READ; grant order */
    ages_result (AGES_CALL *abilities_can_activate)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_grant grant, ages_ab_can_activate* out); /* READ */
    ages_result (AGES_CALL *abilities_try_activate)(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_activate_req* reqs, uint32_t count,
                                                    ages_ab_activate_result* out_results);                              /* MAIN */
    /* MAIN. out_results: count x AGES_AB_ACT_* (OK, FAILED_COST, FAILED_COOLDOWN, FAILED_INVALID). */
    ages_result (AGES_CALL *abilities_commit)(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_activation* acts, uint32_t count,
                                              uint32_t flags, int32_t* out_results);
    ages_result (AGES_CALL *abilities_end)(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_activation* acts, uint32_t count, uint32_t flags); /* MAIN */
    ages_result (AGES_CALL *abilities_cancel)(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_cancel_req* reqs, uint32_t count); /* MAIN */
    ages_result (AGES_CALL *activation_info)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_activation act, ages_ab_activation_info* out); /* READ */
    ages_result (AGES_CALL *activations_list)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor,
                                              ages_ab_activation* out, uint32_t capacity, uint32_t* out_count);          /* READ */
    ages_result (AGES_CALL *inputs_send)(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_input* inputs, uint32_t count); /* MAIN */
    ages_result (AGES_CALL *gameplay_events_send)(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_gameplay_event* events,
                                                  uint32_t count, uint32_t* out_triggered);                             /* MAIN; out_triggered may be null */
    ages_result (AGES_CALL *activation_inhibit)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor, int32_t inhibited); /* MAIN; user activation */

    /* cues */
    ages_result (AGES_CALL *cues_send)(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_cue_send* cues, uint32_t count); /* MAIN */

    /* frame */
    ages_result (AGES_CALL *frame_begin)(ages_plugin_ctx* ctx, ages_ab_world world, float dt, uint32_t* out_range_count); /* MAIN */
    /* RANGE over [begin, end) of out_range_count; worker_index < host worker_count(). */
    ages_result (AGES_CALL *frame_advance_range)(ages_plugin_ctx* ctx, ages_ab_world world, uint32_t begin, uint32_t end, uint32_t worker_index);
    ages_result (AGES_CALL *frame_end)(ages_plugin_ctx* ctx, ages_ab_world world);                                   /* MAIN */
    ages_result (AGES_CALL *frame_step)(ages_plugin_ctx* ctx, ages_ab_world world, float dt);                         /* MAIN; begin + all ranges + end */

    /* events: pointer valid until the next MAIN call on this world */
    ages_result (AGES_CALL *events_get)(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_event** out_events, uint64_t* out_count); /* READ */
    ages_result (AGES_CALL *events_consume)(ages_plugin_ctx* ctx, ages_ab_world world, uint64_t count);               /* MAIN; drop the first count */

    /* networking (milestone 2; AGES_ERR_UNSUPPORTED until query("net") == 1) */
    ages_result (AGES_CALL *net_outbox_get)(ages_plugin_ctx* ctx, ages_ab_world world, const ages_ab_net_msg** out_msgs, uint64_t* out_count); /* READ */
    ages_result (AGES_CALL *net_outbox_consume)(ages_plugin_ctx* ctx, ages_ab_world world, uint64_t count);           /* MAIN */
    ages_result (AGES_CALL *net_receive)(ages_plugin_ctx* ctx, ages_ab_world world, uint64_t from_peer,
                                         const ages_ab_net_msg* msgs, uint32_t count);                                 /* MAIN */
    /* READ. Actors whose replicated state changed after since_seq; out_seq is the new watermark. */
    ages_result (AGES_CALL *net_dirty_actors)(ages_plugin_ctx* ctx, ages_ab_world world, uint64_t since_seq,
                                              ages_ab_actor* out, uint32_t capacity, uint32_t* out_count, uint64_t* out_seq);
    ages_result (AGES_CALL *net_write_actor)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor, int32_t audience,
                                             const ages_writer* out);                                                    /* READ */
    ages_result (AGES_CALL *net_read_actor)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor,
                                            const void* blob, uint64_t blob_size);                                      /* MAIN; client */
    /* MAIN. Client: open a dependent prediction window inside an activation (sends NEW_KEY). */
    ages_result (AGES_CALL *prediction_key_new)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_activation act, ages_ab_pkey* out);

    /* debugging: UTF-8 JSON of one actor's whole state (editor only, slow) */
    ages_result (AGES_CALL *debug_actor_json)(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor, const ages_writer* out); /* READ */
} ages_ability_api;
AGES_ASSERT_SIZE(ages_ability_api, 8 + 58 * 8);

/* query() keys: "max_worlds", "max_actors", "max_period_catchup",
 * "calc_max_instructions", "calc_max_stack", "event_size" (128),
 * "net" (0 until milestone 2), "deterministic" (1). */

AGES_END_C

#endif /* AGES_ABILITY_H */
