/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_move.h - deterministic kinematic character movement with rollback
 * prediction. Public C API of the "move" system library.
 *
 * Our own contract (docs/systems/move/DESIGN.md). The simulation inside the
 * library is ported from Unreal Engine 5.9 and is EULA-only; this header is not.
 * Kind-specific settings and parameter structs (mode settings, layered moves,
 * instant effects, modifiers) are in the derived header
 * native/systems/move/epic/include/ages/epic/ages_move_defs.h. This header
 * never includes it: those structs cross the ABI as (pointer, size) pairs.
 *
 * Engine-neutral. Positions and lengths are host units, time is seconds,
 * angles are radians, quaternions are (x, y, z, w). Directions come from the
 * host's ages_space: "up" is space.up unless a character's gravity says
 * otherwise. An orientation quaternion rotates the reference frame
 * (space.right, space.up, space.forward) onto the character's own
 * (right, up, forward); identity faces space.forward, upright.
 *
 * The tick (fixed step, ARCHITECTURE section 4 frame pattern):
 *   inputs_write / commands_queue / bodies_write      MAIN
 *   tick_begin                                        MAIN
 *   repeat, round = 0, 1, ...:
 *     step_range over characters                      RANGE -> collision queries
 *     (the host runs the queries, results[i] answers queries[i])
 *     resolve_range over the queries                  RANGE
 *   until a round emits no query or round == max_query_rounds
 *   tick_end                                          MAIN  -> events, history
 * Rounds: every step re-runs a character's whole tick from its start state.
 * A query that is already answered returns its real result; a new one is
 * emitted and the run goes on with a speculated result, so one round can emit
 * several queries. A run that used only real results is final. The result of a
 * tick depends only on the start state, the input, the commands and the real
 * query results, never on speculation, rounds or range splits.
 *
 * Threading (docs/ARCHITECTURE.md section 4):
 *   MAIN  never concurrent with any other call into this system;
 *   READ  concurrent with other READ and RANGE calls;
 *   RANGE job-safe over a disjoint index range.
 * RANGE entry points take only the context, a const packet pointer and
 * uint32_t values (no by-value struct larger than 8 bytes).
 *
 * Every table function takes the plugin context first and returns ages_result.
 * Batch input functions apply every valid entry, skip the others, and return
 * the first error.
 */
#ifndef AGES_MOVE_H
#define AGES_MOVE_H

#include "ages/ages_plugin.h"
#include "ages/ages_tags.h"

AGES_BEGIN_C

#define AGES_MOVE_API_MAJOR 1u
#define AGES_MOVE_API_MINOR 0u
#define AGES_MOVE_STATE_SCHEMA 1u

/* Limits (also answered by desc->query under the lower-case name without the prefix). */
#define AGES_MOVE_MAX_WORLDS 64u
#define AGES_MOVE_MAX_CHARACTERS 65536u        /* per world */
#define AGES_MOVE_MAX_MODES 16u                /* per movement set */
#define AGES_MOVE_MAX_CURVES 64u               /* per movement set */
#define AGES_MOVE_MAX_CURVE_SAMPLES 256u
#define AGES_MOVE_MAX_QUERIES_PER_ROUND 16u    /* per character; size step_range's view with this */
#define AGES_MOVE_MAX_QUERIES_PER_TICK 128u    /* per character, all rounds */
#define AGES_MOVE_MAX_QUERY_ROUNDS 32u         /* upper bound of ages_move_world_desc.max_query_rounds */
#define AGES_MOVE_MAX_HITS 4u                  /* hits per query result */
#define AGES_MOVE_MAX_LAYERED_MOVES 8u         /* active per character */
#define AGES_MOVE_MAX_MODIFIERS 8u             /* active per character */
#define AGES_MOVE_MAX_COMMANDS_PER_TICK 16u    /* queued per character per tick */
#define AGES_MOVE_MAX_EVENTS_PER_TICK 8u       /* per character; size tick_end's view with this */
#define AGES_MOVE_MAX_HISTORY 512u             /* ticks; ages_move_world_desc.history_capacity */
#define AGES_MOVE_MAX_BODIES 4096u             /* registered dynamic bodies per world */
#define AGES_MOVE_NET_MAX_INPUTS 16u           /* inputs per net_pack_inputs packet */
#define AGES_MOVE_NET_MAX_STATE_BYTES 512u     /* one net_pack_state output */
#define AGES_MOVE_NET_MAX_INPUT_BYTES 1024u    /* one net_pack_inputs output */

#define AGES_MOVE_NO_TICK (-1ll)               /* "none" for int64_t tick fields */

AGES_DEFINE_HANDLE(ages_move_world);
AGES_DEFINE_HANDLE(ages_move_character);

/* ---- built-in kinds ------------------------------------------------------- */
/* Mode kinds. Settings structs per kind are in ages_move_defs.h. */
#define AGES_MOVE_MODE_WALKING     1
#define AGES_MOVE_MODE_FALLING     2
#define AGES_MOVE_MODE_FLYING      3
#define AGES_MOVE_MODE_NAV_WALKING 4
#define AGES_MOVE_MODE_SWIMMING    5   /* milestone 4 (needs the water system); refused before */

/* Layered move kinds (params in ages_move_defs.h). */
#define AGES_MOVE_LAYERED_LINEAR_VELOCITY 1
#define AGES_MOVE_LAYERED_JUMP_IMPULSE    2   /* upwards speed held over a duration */
#define AGES_MOVE_LAYERED_JUMP_TO         3
#define AGES_MOVE_LAYERED_MOVE_TO         4
#define AGES_MOVE_LAYERED_RADIAL_IMPULSE  5
#define AGES_MOVE_LAYERED_LAUNCH          6
#define AGES_MOVE_LAYERED_MULTI_JUMP      7
#define AGES_MOVE_LAYERED_ROOT_MOTION     8   /* consumes ages_move_input root motion */

/* Instant effect kinds (params in ages_move_defs.h). */
#define AGES_MOVE_EFFECT_TELEPORT       1
#define AGES_MOVE_EFFECT_JUMP_IMPULSE   2
#define AGES_MOVE_EFFECT_APPLY_VELOCITY 3

/* Modifier kinds (params in ages_move_defs.h). */
#define AGES_MOVE_MODIFIER_STANCE 1

/* Stances (ported EStanceMode). */
#define AGES_MOVE_STANCE_NONE   0
#define AGES_MOVE_STANCE_CROUCH 1
#define AGES_MOVE_STANCE_PRONE  2

/* settings_default kinds: the mode kinds above, plus these. */
#define AGES_MOVE_SETTINGS_COMMON 100
#define AGES_MOVE_SETTINGS_STANCE 101

/* ---- movement sets (assets) ------------------------------------------------ *
 * A movement set is the per-character-type configuration: modes with their
 * settings, the shared settings, stance settings and baked curves. The host
 * builds it with set_cook (an opaque, versioned blob the library validates) and
 * registers the bytes with asset_register under a host-chosen id. Sets are not
 * part of the state blob: after a hot-swap the host re-registers them under the
 * same ids before state_load. */

/* One mode of a set. `settings` points to the kind's settings struct from
 * ages_move_defs.h (its first field is its size); null = the kind's defaults. */
typedef struct ages_move_mode_desc {
    uint32_t name_id;          /* ages_name_id of the mode name, unique in the set, e.g. "walking" */
    int32_t kind;              /* AGES_MOVE_MODE_* */
    const void* settings;      /* kind settings, or null */
    ages_tag_set tags;         /* extra tags while this mode is active (the kind's own are implied) */
} ages_move_mode_desc;
AGES_ASSERT_SIZE(ages_move_mode_desc, 48);

/* A curve baked by the host into evenly spaced samples over [t0, t1]; evaluated
 * with linear interpolation and clamped at the ends. components = 1 (float
 * curve) or 3 (vector curve, interleaved xyz). Layered moves refer to curves by id. */
typedef struct ages_move_curve_desc {
    uint32_t id;               /* nonzero, unique in the set */
    uint32_t components;       /* 1 or 3 */
    uint32_t sample_count;     /* 2..AGES_MOVE_MAX_CURVE_SAMPLES */
    float t0, t1;              /* t1 > t0 */
    uint32_t _pad0;
    const float* samples;      /* sample_count * components floats */
} ages_move_curve_desc;
AGES_ASSERT_SIZE(ages_move_curve_desc, 32);

typedef struct ages_move_set_desc {
    uint32_t size; uint32_t version;    /* sizeof, AGES_MOVE_SET_DESC_VERSION */
    const ages_move_mode_desc* modes;
    uint32_t mode_count;                /* 1..AGES_MOVE_MAX_MODES */
    uint32_t default_mode;              /* name id of the starting mode */
    const void* common_settings;        /* ages_move_common_settings, or null = defaults */
    const void* stance_settings;        /* ages_move_stance_settings, or null = defaults */
    const ages_move_curve_desc* curves;
    uint32_t curve_count;
    uint32_t _pad0;
} ages_move_set_desc;
#define AGES_MOVE_SET_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_move_set_desc, 56);

/* ---- worlds ---------------------------------------------------------------- */
/* Speculation policy for queries that are not answered yet (they never change
 * results, only how many rounds a tick needs). */
#define AGES_MOVE_SPECULATE_DEFAULT       0  /* PREVIOUS_TICK */
#define AGES_MOVE_SPECULATE_PREVIOUS_TICK 1  /* the same query slot's result from the previous tick,
                                                moved by the change in its start point; else CLEAR */
#define AGES_MOVE_SPECULATE_CLEAR         2  /* sweeps and traces hit nothing, overlaps are clear. A
                                                character whose tick needs more than max_query_rounds
                                                never finishes it */

/* World flags. */
#define AGES_MOVE_WORLD_CHARACTER_COLLISION 1u /* the library sweeps characters against each other
                                                  (capsules at their tick start); the host excludes
                                                  character colliders from its queries */
#define AGES_MOVE_WORLD_NETWORKED           2u /* keep remote-input buffers and proxy samples */

typedef struct ages_move_world_desc {
    uint32_t size; uint32_t version;    /* sizeof, AGES_MOVE_WORLD_DESC_VERSION */
    double tick_seconds;                /* fixed step, e.g. 1/60 */
    int64_t first_tick;                 /* number of the first tick_begin */
    uint32_t flags;                     /* AGES_MOVE_WORLD_* */
    uint32_t history_capacity;          /* ticks kept for rollback: power of two, 2..AGES_MOVE_MAX_HISTORY */
    uint32_t max_query_rounds;          /* 1..AGES_MOVE_MAX_QUERY_ROUNDS; 0 = 16 */
    int32_t speculation;                /* AGES_MOVE_SPECULATE_* */
    uint64_t user;
} ages_move_world_desc;
#define AGES_MOVE_WORLD_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_move_world_desc, 48);

/* ---- characters ------------------------------------------------------------ */
/* Network roles (ported network prediction roles). */
#define AGES_MOVE_ROLE_STANDALONE 0  /* no networking: no corrections, no remote input */
#define AGES_MOVE_ROLE_AUTHORITY  1  /* server: simulates from remote (or local) input */
#define AGES_MOVE_ROLE_AUTONOMOUS 2  /* owning client: predicts and reconciles */
#define AGES_MOVE_ROLE_SIMULATED  3  /* other clients' view: interpolates server samples */

/* Character flags. */
#define AGES_MOVE_CHAR_HANDLE_JUMP    1u  /* jump on AGES_MOVE_INPUT_JUMP_JUST_PRESSED when on ground */
#define AGES_MOVE_CHAR_HANDLE_STANCE  2u  /* crouch while AGES_MOVE_INPUT_WANTS_CROUCH is set */
#define AGES_MOVE_CHAR_PLANAR         4u  /* constrain movement to the plane below */

/* The capsule is the character's collision shape. half_height includes the
 * hemispheres (total height = 2 * half_height); its axis is the character's up.
 * The character's position is the capsule centre. */
typedef struct ages_move_capsule {
    float radius;
    float half_height;                  /* >= radius */
} ages_move_capsule;
AGES_ASSERT_SIZE(ages_move_capsule, 8);

typedef struct ages_move_character_desc {
    uint32_t size; uint32_t version;    /* sizeof, AGES_MOVE_CHARACTER_DESC_VERSION */
    uint64_t set_id;                    /* registered movement set */
    uint64_t user;                      /* echoed in queries and events */
    ages_move_capsule capsule;
    int32_t role;                       /* AGES_MOVE_ROLE_* */
    uint32_t flags;                     /* AGES_MOVE_CHAR_* */
    ages_vec3 position;                 /* capsule centre */
    uint32_t start_mode;                /* mode name id; 0 = the set's default mode */
    ages_quat orientation;
    ages_vec3 velocity;
    uint32_t channel;                   /* host-defined collision filter, copied into every query */
    ages_vec3 gravity;                  /* acceleration, units/s^2; zero = -space.up * 9.81 m/s^2 */
    uint32_t _pad0;
    ages_vec3 plane_normal;             /* AGES_MOVE_CHAR_PLANAR only */
    uint32_t _pad1;
    ages_vec3 plane_origin;
    uint32_t _pad2;
} ages_move_character_desc;
#define AGES_MOVE_CHARACTER_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_move_character_desc, 136);

/* ---- inputs ---------------------------------------------------------------- */
/* Move input types (ported EMoveInputType). */
#define AGES_MOVE_INPUT_NONE        0
#define AGES_MOVE_INPUT_DIRECTIONAL 1  /* intent, per-axis magnitude in [-1, 1] */
#define AGES_MOVE_INPUT_VELOCITY    2  /* desired velocity, units/s */

/* Input flags. */
#define AGES_MOVE_INPUT_JUMP_PRESSED      1u
#define AGES_MOVE_INPUT_JUMP_JUST_PRESSED 2u
#define AGES_MOVE_INPUT_WANTS_CROUCH      4u
#define AGES_MOVE_INPUT_USING_BASE        8u  /* move_input and orientation_intent are in base_body's frame */
#define AGES_MOVE_INPUT_HAS_ROOT_MOTION  16u  /* root_motion_* hold this tick's animation root motion */

/* One character's input for one tick (ported FCharacterDefaultInputs, plus root
 * motion so an animation-driven move is input, and so it is predicted, sent and
 * re-simulated like every other input). */
typedef struct ages_move_input {
    ages_vec3 move_input;               /* by move_input_type; world (or base) space */
    int32_t move_input_type;            /* AGES_MOVE_INPUT_NONE/DIRECTIONAL/VELOCITY */
    ages_vec3 orientation_intent;       /* desired facing direction; zero = keep facing */
    uint32_t flags;                     /* AGES_MOVE_INPUT_* */
    ages_quat control_rotation;         /* the player's view rotation (optional, for host logic) */
    ages_vec3 root_motion_translation;  /* this tick's root motion, character space at tick start */
    uint32_t suggested_mode;            /* mode name id the input suggests, 0 = none */
    ages_quat root_motion_rotation;
    uint64_t base_body;                 /* AGES_MOVE_INPUT_USING_BASE */
    uint32_t base_bone;                 /* name id, 0 = none */
    uint32_t buttons;                   /* host-defined bits; kept in history and sent, not read here */
} ages_move_input;
AGES_ASSERT_SIZE(ages_move_input, 96);

typedef struct ages_move_input_write {
    ages_move_character character;
    int64_t tick;                       /* AGES_MOVE_NO_TICK = the next tick_begin */
    ages_move_input input;
} ages_move_input_write;
AGES_ASSERT_SIZE(ages_move_input_write, 112);

/* ---- commands -------------------------------------------------------------- */
/* Commands change a character from outside its input: layered moves, instant
 * effects, modifiers, mode requests. Each is applied at the start of its tick and
 * recorded in history, so a re-simulation re-applies it at the same tick. */
#define AGES_MOVE_CMD_LAYERED_MOVE    1  /* kind = AGES_MOVE_LAYERED_*; id = the move's id */
#define AGES_MOVE_CMD_INSTANT_EFFECT  2  /* kind = AGES_MOVE_EFFECT_* */
#define AGES_MOVE_CMD_MODIFIER_ADD    3  /* kind = AGES_MOVE_MODIFIER_*; id = the modifier's id */
#define AGES_MOVE_CMD_MODIFIER_CANCEL 4  /* target = id from MODIFIER_ADD */
#define AGES_MOVE_CMD_CANCEL_TAG      5  /* cancels moves and modifiers carrying `tag` */
#define AGES_MOVE_CMD_SET_MODE        6  /* mode = name id */

/* Command flags. */
#define AGES_MOVE_CMDF_EXACT_TAG 1u      /* CANCEL_TAG: exact match only (else tag parents match) */
#define AGES_MOVE_CMDF_REENTER   2u      /* SET_MODE: re-enter if already in that mode */
#define AGES_MOVE_CMDF_IMMEDIATE 4u      /* SET_MODE: switch before this tick's move (else queued) */

typedef struct ages_move_command {
    ages_move_character character;
    int64_t tick;                       /* tick to apply at; AGES_MOVE_NO_TICK or a past tick = next tick */
    int32_t type;                       /* AGES_MOVE_CMD_* */
    int32_t kind;                       /* move / effect / modifier kind */
    const void* params;                 /* the kind's params struct (ages_move_defs.h), copied */
    uint32_t tag;                       /* tag id carried by a move or modifier, or CANCEL_TAG's tag */
    uint32_t mode;                      /* SET_MODE */
    uint32_t target;                    /* MODIFIER_CANCEL */
    uint32_t flags;                     /* AGES_MOVE_CMDF_* */
} ages_move_command;
AGES_ASSERT_SIZE(ages_move_command, 48);

/* ---- dynamic bodies (moving platforms) ------------------------------------- *
 * A host object that characters can stand on and that moves on its own. Its pose
 * for each tick is written before tick_begin and kept in history, so movement on
 * a base re-simulates with the base where it was. Query hits name it by id. */
typedef struct ages_move_body_pose {
    uint64_t body;                      /* host body id, nonzero */
    ages_quat rotation;
    ages_vec3 position;
    uint32_t _pad0;
    ages_vec3 linear_velocity;          /* units/s */
    uint32_t _pad1;
    ages_vec3 angular_velocity;         /* world rotation vector, rad/s */
    uint32_t _pad2;
} ages_move_body_pose;
AGES_ASSERT_SIZE(ages_move_body_pose, 72);

/* ---- collision queries (the host round) ------------------------------------ */
#define AGES_MOVE_QUERY_SWEEP_CAPSULE 1  /* multi-hit sweep from start to end */
#define AGES_MOVE_QUERY_SWEEP_BOX     2  /* multi-hit box sweep (flat-base floor checks) */
#define AGES_MOVE_QUERY_LINE          3  /* single closest blocking hit */
#define AGES_MOVE_QUERY_OVERLAP       4  /* capsule at start blocked by anything? (end unused) */
#define AGES_MOVE_QUERY_NAV_PROJECT   5  /* project start onto the navigation mesh within box_half */

/* Query flags. */
#define AGES_MOVE_QF_INFLATE 1u          /* OVERLAP: the shape is already inflated; test as given */

/* A query from the library. Shapes are oriented by `rotation`; the capsule's axis
 * is the rotated space.up. Box half extents are along the rotated space.right,
 * space.up and space.forward. Queries ignore the querying character itself. */
typedef struct ages_move_query {
    ages_move_character character;
    uint64_t user;                      /* the character's desc.user */
    uint32_t character_index;           /* dense index this tick (echo; used by resolve_range) */
    uint32_t slot;                      /* journal slot (echo) */
    int32_t kind;                       /* AGES_MOVE_QUERY_* */
    uint32_t channel;                   /* the character's desc.channel */
    ages_vec3 start;
    uint32_t flags;                     /* AGES_MOVE_QF_* */
    ages_vec3 end;
    float radius;                       /* capsule */
    ages_quat rotation;
    float half_height;                  /* capsule, including the hemispheres */
    ages_vec3 box_half;                 /* box; NAV_PROJECT: search extent */
} ages_move_query;
AGES_ASSERT_SIZE(ages_move_query, 96);

/* Hit flags. */
#define AGES_MOVE_HIT_BLOCKING          1u
#define AGES_MOVE_HIT_START_PENETRATING 2u   /* the shape overlapped at the start: time 0, with
                                                normal and penetration_depth of the overlap */
#define AGES_MOVE_HIT_NO_STEP_UP        4u   /* the surface refuses step-up ("can character step up") */
#define AGES_MOVE_HIT_SLOPE_OVERRIDE    8u   /* walkable_slope_cos overrides the mode's setting */
#define AGES_MOVE_HIT_DYNAMIC_BODY     16u   /* `body` is a registered dynamic body (can be a base) */

typedef struct ages_move_hit {
    uint32_t flags;                     /* AGES_MOVE_HIT_* */
    float time;                         /* [0, 1] along start -> end, before any pull-back */
    float distance;                     /* time * |end - start| */
    ages_vec3 location;                 /* shape centre at the hit */
    ages_vec3 normal;                   /* separation normal of the shape */
    ages_vec3 impact_point;
    ages_vec3 impact_normal;            /* surface normal at impact_point; on an edge or corner,
                                         * that of the face most against the sweep */
    float penetration_depth;            /* START_PENETRATING only */
    float walkable_slope_cos;           /* SLOPE_OVERRIDE only */
    uint32_t surface;                   /* host material id, 0 = none */
    uint64_t body;                      /* host body id, 0 = static world */
} ages_move_hit;
AGES_ASSERT_SIZE(ages_move_hit, 80);

/* Result flags. */
#define AGES_MOVE_RESULT_OVERLAP_BLOCKED 1u  /* OVERLAP: something blocks the shape */
#define AGES_MOVE_RESULT_NAV_FOUND       2u  /* NAV_PROJECT: hits[0].location is the projected point */
#define AGES_MOVE_RESULT_TRUNCATED       4u  /* more hits existed than AGES_MOVE_MAX_HITS */

/* The answer to one query. Sweeps return every hit that started penetrating
 * (normal and penetration_depth filled) and the first blocking hit that did not,
 * up to AGES_MOVE_MAX_HITS, sorted by time; the library picks among them. LINE
 * returns at most one hit. OVERLAP and NAV_PROJECT use flags (and hits[0]). */
typedef struct ages_move_query_result {
    uint32_t hit_count;                 /* 0..AGES_MOVE_MAX_HITS */
    uint32_t flags;                     /* AGES_MOVE_RESULT_* */
    ages_move_hit hits[4];
} ages_move_query_result;
AGES_ASSERT_SIZE(ages_move_query_result, 328);

/* Optional in-library query backend (a native provider such as the AGES physics
 * system). With one attached, step_range answers queries itself and a tick needs
 * no host round. It is called from RANGE, so it must be thread-safe and must not
 * call into an engine. */
typedef ages_result (AGES_CALL *ages_move_query_fn)(void* user, const ages_move_query* queries,
                                                    uint32_t count, ages_move_query_result* out_results);
typedef struct ages_move_query_provider {
    void* user;
    ages_move_query_fn query;           /* null detaches */
} ages_move_query_provider;
AGES_ASSERT_SIZE(ages_move_query_provider, 16);

/* ---- tick packets (RANGE) --------------------------------------------------- */
typedef struct ages_move_step_packet {
    ages_move_world world;
    uint32_t round;                     /* 0, 1, ... within the current tick */
    uint32_t _pad0;
    const ages_view* queries;           /* out: ages_move_query; count >= (end - begin) * AGES_MOVE_MAX_QUERIES_PER_ROUND */
} ages_move_step_packet;
AGES_ASSERT_SIZE(ages_move_step_packet, 24);

typedef struct ages_move_resolve_packet {
    ages_move_world world;
    const ages_cview* queries;          /* ages_move_query, this round, as concatenated by the host */
    const ages_cview* results;          /* ages_move_query_result, results[i] answers queries[i] */
} ages_move_resolve_packet;
AGES_ASSERT_SIZE(ages_move_resolve_packet, 24);

/* Presentation: the transform to render, between the last two ticks plus any
 * decaying correction offset (prediction). */
typedef struct ages_move_present_packet {
    ages_move_world world;
    float alpha;                        /* [0, 1] position between the previous and the last tick */
    float frame_seconds;                /* render frame time, for correction decay */
    const ages_view* transforms;        /* out: ages_transform per character (scale = 1) */
} ages_move_present_packet;
AGES_ASSERT_SIZE(ages_move_present_packet, 24);

/* ---- outputs ------------------------------------------------------------- */
/* Character state after a tick (ported FMoverDefaultSyncState, axis-neutral). */
typedef struct ages_move_sync_state {
    ages_vec3 position;                 /* capsule centre, world */
    uint32_t mode;                      /* active mode name id */
    ages_quat orientation;
    ages_vec3 velocity;                 /* units/s, world */
    uint32_t flags;                     /* AGES_MOVE_SYNC_* */
    ages_vec3 angular_velocity;         /* rotation vector, rad/s, applied as orientation * exp(w dt) */
    uint32_t base_bone;                 /* name id, 0 = none */
    ages_vec3 move_direction_intent;
    uint32_t _pad0;
    uint64_t base_body;                 /* 0 = not on a dynamic base */
    ages_quat base_rotation;            /* base pose captured with the state */
    ages_vec3 base_position;
    uint32_t _pad1;
} ages_move_sync_state;
#define AGES_MOVE_SYNC_ON_GROUND  1u     /* the mode has the on-ground tag */
#define AGES_MOVE_SYNC_IN_AIR     2u
#define AGES_MOVE_SYNC_CROUCHED   4u
AGES_ASSERT_SIZE(ages_move_sync_state, 120);

/* Events (tick_end). */
#define AGES_MOVE_EVENT_MODE_CHANGED         1  /* a = previous mode, b = new mode */
#define AGES_MOVE_EVENT_IMPACT               2  /* hit: the blocking hit; v0 = the attempted move */
#define AGES_MOVE_EVENT_LAYERED_MOVE_ENDED   3  /* a = move id, b = kind */
#define AGES_MOVE_EVENT_MODIFIER_ENDED       4  /* a = modifier id, b = kind */
#define AGES_MOVE_EVENT_TELEPORT_SUCCEEDED   5  /* v0 = from, v1 = to */
#define AGES_MOVE_EVENT_TELEPORT_FAILED      6  /* v0 = from, v1 = requested */
#define AGES_MOVE_EVENT_JUMPED               7  /* from HANDLE_JUMP */
#define AGES_MOVE_EVENT_STANCE_CHANGED       8  /* a = new stance (AGES_MOVE_STANCE_*), b = previous */
#define AGES_MOVE_EVENT_QUERY_BUDGET         9  /* the tick ran out of rounds; the character kept its start state */
#define AGES_MOVE_EVENT_CORRECTED           10  /* prediction: v0 = position error before the re-simulation */

#define AGES_MOVE_EVENTF_RESIM 1u          /* raised while re-simulating (usually already seen) */

typedef struct ages_move_event {
    ages_move_character character;
    uint64_t user;
    int64_t tick;
    int32_t kind;                       /* AGES_MOVE_EVENT_* */
    uint32_t flags;                     /* AGES_MOVE_EVENTF_* */
    uint32_t a, b;
    ages_vec3 v0;
    uint32_t _pad0;
    ages_vec3 v1;
    uint32_t _pad1;
    ages_move_hit hit;                  /* IMPACT only */
} ages_move_event;
AGES_ASSERT_SIZE(ages_move_event, 152);

/* World statistics of the last tick (spike measurements and the debugger). */
typedef struct ages_move_world_stats {
    uint32_t size; uint32_t version;    /* the caller sets both; AGES_MOVE_WORLD_STATS_VERSION */
    int64_t last_tick;                  /* AGES_MOVE_NO_TICK before the first tick_end */
    int64_t resim_from;                 /* pending re-simulation start, or AGES_MOVE_NO_TICK */
    uint32_t character_count;
    uint32_t rounds;                    /* rounds the last tick used */
    uint32_t queries;                   /* queries answered by the host in the last tick */
    uint32_t speculated;                /* queries emitted under a speculated earlier result */
    uint32_t budget_exceeded;           /* characters that hit max_query_rounds */
    uint32_t corrections;               /* reconciles that diverged since the last tick_end */
    uint32_t max_rounds_seen;           /* since world_create */
    uint32_t _pad0;
} ages_move_world_stats;
#define AGES_MOVE_WORLD_STATS_VERSION 1u
AGES_ASSERT_SIZE(ages_move_world_stats, 56);

/* tick_begin flags. */
#define AGES_MOVE_TICK_RESIM 1u          /* the host is re-simulating (see resim_begin) */

/* Net state audiences. */
#define AGES_MOVE_NET_OWNER 1            /* full state for the owning client's reconcile */
#define AGES_MOVE_NET_PROXY 2            /* pose, velocity and mode for other clients */

typedef struct ages_move_net_packet {
    ages_move_character character;      /* the receiver's handle for that character */
    int64_t tick;                       /* the sender's tick (server tick for state) */
    const void* data;
    uint32_t size;
    uint32_t _pad0;
} ages_move_net_packet;
AGES_ASSERT_SIZE(ages_move_net_packet, 32);

/* ---- function table ------------------------------------------------------ */
typedef struct ages_move_api {
    uint32_t size; uint32_t version;    /* sizeof(ages_move_api), AGES_MOVE_API_MINOR */

    /* ANY (no context state): fills a settings struct of ages_move_defs.h with the
     * 5.9 defaults converted to the host's units (space.meters_per_unit) and
     * radians. `out` must start with its own size field set by the caller. */
    ages_result (AGES_CALL *settings_default)(ages_plugin_ctx* ctx, int32_t kind, void* out);
    /* ANY: validates the desc and writes a movement set blob. */
    ages_result (AGES_CALL *set_cook)(ages_plugin_ctx* ctx, const ages_move_set_desc* desc, const ages_writer* out);
    /* MAIN: validates and copies the blob (blob.data, blob.count bytes, stride 1).
     * Re-registering an id with new bytes takes effect at each user's next tick. */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, uint64_t asset_id, ages_cview blob);
    /* MAIN: AGES_ERR_STATE while a character uses it. */
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, uint64_t asset_id);

    /* MAIN */
    ages_result (AGES_CALL *world_create)(ages_plugin_ctx* ctx, const ages_move_world_desc* desc, ages_move_world* out_world);
    ages_result (AGES_CALL *world_destroy)(ages_plugin_ctx* ctx, ages_move_world world);
    /* MAIN: adds to the world's tag hierarchy (same rules as the sobj system). */
    ages_result (AGES_CALL *tags_define)(ages_plugin_ctx* ctx, ages_move_world world, const uint32_t* id_parent_pairs, uint32_t count);
    /* MAIN: attach or detach (provider->query null) an in-library query backend. */
    ages_result (AGES_CALL *world_set_query_provider)(ages_plugin_ctx* ctx, ages_move_world world, const ages_move_query_provider* provider);
    /* READ */
    ages_result (AGES_CALL *world_stats)(ages_plugin_ctx* ctx, ages_move_world world, ages_move_world_stats* out_stats);

    /* MAIN: the character joins at the next tick_begin. */
    ages_result (AGES_CALL *character_create)(ages_plugin_ctx* ctx, ages_move_world world, const ages_move_character_desc* desc,
                                              ages_move_character* out_character);
    ages_result (AGES_CALL *character_destroy)(ages_plugin_ctx* ctx, ages_move_character character);
    /* MAIN: capsule change (e.g. a different character); refused while crouched. */
    ages_result (AGES_CALL *character_set_capsule)(ages_plugin_ctx* ctx, ages_move_character character, ages_move_capsule capsule);
    /* MAIN: replaces the state outright (spawn, cut-scene) and clears the character's history. */
    ages_result (AGES_CALL *character_set_state)(ages_plugin_ctx* ctx, ages_move_character character, const ages_move_sync_state* state);
    /* READ: dense index order of the current tick (creation order); out has count handles. */
    ages_result (AGES_CALL *characters_list)(ages_plugin_ctx* ctx, ages_move_world world, ages_move_character* out, uint32_t capacity,
                                             uint32_t* out_count);

    /* MAIN: per-tick inputs, commands and dynamic body poses (before tick_begin). */
    ages_result (AGES_CALL *inputs_write)(ages_plugin_ctx* ctx, const ages_move_input_write* inputs, uint32_t count);
    /* MAIN: out_ids (optional, count entries) receive each command's move or modifier id, else 0. */
    ages_result (AGES_CALL *commands_queue)(ages_plugin_ctx* ctx, const ages_move_command* commands, uint32_t count, uint32_t* out_ids);
    ages_result (AGES_CALL *bodies_write)(ages_plugin_ctx* ctx, ages_move_world world, int64_t tick, const ages_move_body_pose* poses,
                                          uint32_t count);

    /* MAIN: starts `tick` (last tick + 1, or the re-simulation cursor with
     * AGES_MOVE_TICK_RESIM, where inputs, commands and body poses come from history). */
    ages_result (AGES_CALL *tick_begin)(ages_plugin_ctx* ctx, ages_move_world world, int64_t tick, uint32_t flags,
                                        uint32_t* out_character_count);
    /* RANGE over characters [begin, end) of the dense order. Writes this round's
     * new queries, packed and in character order, to the start of the packet's
     * view and their number to *out_count. Concatenating consecutive ranges equals
     * one call over their union. */
    ages_result (AGES_CALL *step_range)(ages_plugin_ctx* ctx, const ages_move_step_packet* packet, uint32_t begin, uint32_t end,
                                        uint32_t* out_count);
    /* RANGE over queries [begin, end) of the round's concatenated queries: stores
     * each result with its character. */
    ages_result (AGES_CALL *resolve_range)(ages_plugin_ctx* ctx, const ages_move_resolve_packet* packet, uint32_t begin, uint32_t end);
    /* MAIN: commits the tick (history, events). A character still waiting on
     * queries keeps its start state and raises AGES_MOVE_EVENT_QUERY_BUDGET.
     * events->count >= character_count * AGES_MOVE_MAX_EVENTS_PER_TICK. */
    ages_result (AGES_CALL *tick_end)(ages_plugin_ctx* ctx, ages_move_world world, const ages_view* events, uint32_t* out_event_count);

    /* READ: states after the last tick_end, in dense order (count = character count). */
    ages_result (AGES_CALL *sync_states)(ages_plugin_ctx* ctx, ages_move_world world, const ages_view* out_states);
    /* READ: one character's state at a past tick still in history. */
    ages_result (AGES_CALL *history_read)(ages_plugin_ctx* ctx, ages_move_character character, int64_t tick, ages_move_sync_state* out_state);
    /* READ: a registered body's pose at a past tick (the binding restores colliders before re-simulated queries). */
    ages_result (AGES_CALL *body_pose_at)(ages_plugin_ctx* ctx, ages_move_world world, uint64_t body, int64_t tick,
                                          ages_move_body_pose* out_pose);
    /* RANGE over characters: render transforms. */
    ages_result (AGES_CALL *present_range)(ages_plugin_ctx* ctx, const ages_move_present_packet* packet, uint32_t begin, uint32_t end);
    /* READ: the tag ids active on a character (mode, moves, modifiers); count in *out_count. */
    ages_result (AGES_CALL *character_tags)(ages_plugin_ctx* ctx, ages_move_character character, uint32_t* out_ids, uint32_t capacity,
                                            uint32_t* out_count);

    /* ---- prediction and networking (milestone 3; ported network prediction rules) ---- */
    /* READ: client side. The last `count` (<= AGES_MOVE_NET_MAX_INPUTS) inputs up to the last tick, for the server. */
    ages_result (AGES_CALL *net_pack_inputs)(ages_plugin_ctx* ctx, ages_move_character character, uint32_t count, const ages_view* out_bytes,
                                             uint32_t* out_size);
    /* READ: server side. The character's state after `tick` for an audience (AGES_MOVE_NET_*). */
    ages_result (AGES_CALL *net_pack_state)(ages_plugin_ctx* ctx, ages_move_character character, int64_t tick, int32_t audience,
                                            const ages_view* out_bytes, uint32_t* out_size);
    /* MAIN: server: input packets go to remote-input buffers (fault rules).
     * Client: state packets reconcile AUTONOMOUS characters (they may schedule a
     * re-simulation) and feed SIMULATED characters' interpolation. *out_resim_from
     * is the earliest tick to re-simulate from, or AGES_MOVE_NO_TICK. */
    ages_result (AGES_CALL *net_receive)(ages_plugin_ctx* ctx, ages_move_world world, const ages_move_net_packet* packets, uint32_t count,
                                         int64_t* out_resim_from);
    /* MAIN: restores every character to the start of `tick` (from history and
     * received corrections). The host then runs tick_begin(RESIM) ... tick_end for
     * each tick up to the last one, and the world returns to normal ticking. */
    ages_result (AGES_CALL *resim_begin)(ages_plugin_ctx* ctx, ages_move_world world, int64_t tick);
} ages_move_api;
AGES_ASSERT_SIZE(ages_move_api, 8 + 30 * 8);

AGES_END_C

#endif /* AGES_MOVE_H */
