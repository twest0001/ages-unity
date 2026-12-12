// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AIModule/Classes/EnvironmentQuery/EnvQueryTypes.h (EEnvTestPurpose, EEnvTestFilterType,
//           EEnvTestScoreEquation, EEnvTestCost, EEnvTestFilterOperator, EEnvTestScoreOperator, EEnvQueryStatus,
//           EEnvQueryRunMode, EEnvQueryResultNormalizationOption, EEnvQueryTrace, EEnvTraceShape, EEnvOverlapShape,
//           EEnvDirection, EEnvQueryTestClamping, FEnvDirection, FEnvTraceData, FEnvOverlapData);
//           Engine/Source/Runtime/AIModule/Classes/EnvironmentQuery/EnvQueryTest.h (UEnvQueryTest settings, EEQSNormalizationType);
//           Engine/Source/Runtime/AIModule/Classes/EnvironmentQuery/EnvQueryGenerator.h and Generators/*.h (generator settings);
//           Engine/Source/Runtime/AIModule/Classes/EnvironmentQuery/Tests/*.h (test settings and modes);
//           Engine/Source/Runtime/AIModule/Classes/Perception/AISenseConfig*.h, AIPerceptionTypes.h,
//           Engine/Source/Runtime/AIModule/Classes/GenericTeamAgentInterface.h (sense configs, affiliation, team attitude)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* The query template model and sense configurations of the "envq" system
 * (native/systems/envq/include/ages/ages_envq.h). The API takes these structs as
 * `const void*` so that our own header never includes this derived one.
 *
 * Every enum keeps the value of the 5.9 enum it mirrors. Distances are in host
 * units, angles in radians (5.9 uses degrees in assets; the binding converts),
 * directions are resolved through ages_space: "horizontal" means the plane
 * orthogonal to space.up, "vertical" means along space.up, and an angle about up
 * is measured from space.forward toward space.right.
 *
 * Settable numbers are ages_envq_value: a default plus an optional named query
 * parameter (the 5.9 FAIDataProvider*Value bound to UAIDataProvider_QueryParams).
 * A parameter missing from the run request reads as 0, as in 5.9. Ints are the
 * float truncated toward zero; bools are value > 0.
 *
 * Templates are copied by template_register; nothing here is retained. */
#ifndef AGES_EPIC_ENVQ_DEFS_H
#define AGES_EPIC_ENVQ_DEFS_H

#include "ages/ages_abi.h"

AGES_BEGIN_C

#define AGES_ENVQ_DEFS_VERSION 1u

/* ---- query run modes (EEnvQueryRunMode) ---------------------------------- */
#define AGES_ENVQ_RUN_SINGLE_BEST       0 /* first item with the best score */
#define AGES_ENVQ_RUN_RANDOM_BEST_5PCT  1 /* random item scoring >= 95% of the best */
#define AGES_ENVQ_RUN_RANDOM_BEST_25PCT 2 /* random item scoring >= 75% of the best */
#define AGES_ENVQ_RUN_ALL_MATCHING      3 /* every item that passed, best first */
#define AGES_ENVQ_RUN_MODE_COUNT        4

/* ---- query status (EEnvQueryStatus) -------------------------------------- */
#define AGES_ENVQ_STATUS_PROCESSING    0
#define AGES_ENVQ_STATUS_SUCCESS       1
#define AGES_ENVQ_STATUS_FAILED        2 /* finished with no item */
#define AGES_ENVQ_STATUS_ABORTED       3
#define AGES_ENVQ_STATUS_OWNER_LOST    4 /* querier entity removed while running */
#define AGES_ENVQ_STATUS_MISSING_PARAM 5 /* reserved, as in 5.9 (missing params read as 0) */

/* ---- result normalization (EEnvQueryResultNormalizationOption) ------------ */
#define AGES_ENVQ_NORMALIZE_DEFAULT    0 /* only ALL_MATCHING results are normalized to 0..1 */
#define AGES_ENVQ_NORMALIZE_NORMALIZED 1 /* every mode */
#define AGES_ENVQ_NORMALIZE_UNALTERED  2 /* no mode */

/* ---- test settings --------------------------------------------------------- */
#define AGES_ENVQ_PURPOSE_FILTER           0 /* EEnvTestPurpose */
#define AGES_ENVQ_PURPOSE_SCORE            1
#define AGES_ENVQ_PURPOSE_FILTER_AND_SCORE 2

#define AGES_ENVQ_FILTER_MINIMUM 0 /* EEnvTestFilterType: numeric tests */
#define AGES_ENVQ_FILTER_MAXIMUM 1
#define AGES_ENVQ_FILTER_RANGE   2
#define AGES_ENVQ_FILTER_MATCH   3 /* boolean tests */

#define AGES_ENVQ_SCORE_LINEAR         0 /* EEnvTestScoreEquation */
#define AGES_ENVQ_SCORE_SQUARE         1
#define AGES_ENVQ_SCORE_INVERSE_LINEAR 2
#define AGES_ENVQ_SCORE_SQUARE_ROOT    3
#define AGES_ENVQ_SCORE_CONSTANT       4 /* weight if the normalized score is > 0, else 0 */

#define AGES_ENVQ_COST_LOW    0 /* EEnvTestCost: auto-sort order */
#define AGES_ENVQ_COST_MEDIUM 1
#define AGES_ENVQ_COST_HIGH   2
#define AGES_ENVQ_COST_DEFAULT -1 /* ours: the test kind's 5.9 default */

#define AGES_ENVQ_CONTEXT_FILTER_ALL_PASS 0 /* EEnvTestFilterOperator */
#define AGES_ENVQ_CONTEXT_FILTER_ANY_PASS 1

#define AGES_ENVQ_CONTEXT_SCORE_AVERAGE  0 /* EEnvTestScoreOperator */
#define AGES_ENVQ_CONTEXT_SCORE_MIN      1
#define AGES_ENVQ_CONTEXT_SCORE_MAX      2
#define AGES_ENVQ_CONTEXT_SCORE_MULTIPLY 3

#define AGES_ENVQ_CLAMP_NONE             0 /* EEnvQueryTestClamping */
#define AGES_ENVQ_CLAMP_SPECIFIED        1
#define AGES_ENVQ_CLAMP_FILTER_THRESHOLD 2

#define AGES_ENVQ_NORMALIZATION_ABSOLUTE 0 /* EEQSNormalizationType: 0 is the base */
#define AGES_ENVQ_NORMALIZATION_RELATIVE 1 /* the lowest item value is the base */

/* ---- traces, overlaps, directions ------------------------------------------ */
#define AGES_ENVQ_TRACE_NONE                   0 /* EEnvQueryTrace */
#define AGES_ENVQ_TRACE_NAVIGATION             1
#define AGES_ENVQ_TRACE_GEOMETRY_BY_CHANNEL    2
#define AGES_ENVQ_TRACE_GEOMETRY_BY_PROFILE    3
#define AGES_ENVQ_TRACE_NAVIGATION_OVER_LEDGES 4

#define AGES_ENVQ_SHAPE_LINE    0 /* EEnvTraceShape */
#define AGES_ENVQ_SHAPE_BOX     1
#define AGES_ENVQ_SHAPE_SPHERE  2
#define AGES_ENVQ_SHAPE_CAPSULE 3

#define AGES_ENVQ_OVERLAP_BOX     0 /* EEnvOverlapShape */
#define AGES_ENVQ_OVERLAP_SPHERE  1
#define AGES_ENVQ_OVERLAP_CAPSULE 2

#define AGES_ENVQ_DIR_TWO_POINTS 0 /* EEnvDirection */
#define AGES_ENVQ_DIR_ROTATION   1

#define AGES_ENVQ_SPACING_BY_SPACE_BETWEEN    0 /* EEnvQueryPointSpacingMethod */
#define AGES_ENVQ_SPACING_BY_NUMBER_OF_POINTS 1

/* ages_envq_trace.flags */
#define AGES_ENVQ_TRACE_COMPLEX       1u /* bTraceComplex */
#define AGES_ENVQ_TRACE_ONLY_BLOCKING 2u /* bOnlyBlockingHits (overlaps) */

/* ---- contexts --------------------------------------------------------------- */
/* Context ids name a set of locations/rotations/entities a test or generator
 * reads. 1 and 2 are built in; every other non-zero id is a host context whose
 * values the run request supplies (the 5.9 Blueprint and C++ context classes
 * become host code). Hosts derive ids with ages_name_id(name) and must avoid
 * the values below 16. */
#define AGES_ENVQ_CTX_NONE    0u
#define AGES_ENVQ_CTX_QUERIER 1u /* UEnvQueryContext_Querier */
#define AGES_ENVQ_CTX_ITEM    2u /* UEnvQueryContext_Item: re-evaluated per item */
#define AGES_ENVQ_CTX_FIRST_HOST 16u

/* ---- item types --------------------------------------------------------------- */
#define AGES_ENVQ_ITEM_POINT          0 /* UEnvQueryItemType_Point */
#define AGES_ENVQ_ITEM_ORIENTED_POINT 1 /* UEnvQueryItemType_OrientedPoint */
#define AGES_ENVQ_ITEM_ENTITY         2 /* UEnvQueryItemType_Actor: entity id + its pose at generation */

/* A number set in the template or bound to a named query parameter. */
typedef struct ages_envq_value {
    float    value; /* default (used when param is 0) */
    uint32_t param; /* ages_name_id(parameter name), 0 = constant */
} ages_envq_value;
AGES_ASSERT_SIZE(ages_envq_value, 8);

/* FEnvTraceData. 5.9 defaults: project down/up 1024 cm, extents 10 cm, line,
 * mode NONE. Extents are half extents in the shape's frame: x along the trace
 * (or space.forward for projections), y to its side, z along space.up.
 * channel and nav_filter are opaque host ids (collision layer mask or profile
 * name id; navigation query filter / area mask). */
typedef struct ages_envq_trace {
    int32_t  mode;          /* AGES_ENVQ_TRACE_* */
    int32_t  shape;         /* AGES_ENVQ_SHAPE_* */
    uint32_t channel;
    uint32_t nav_filter;
    uint32_t flags;         /* AGES_ENVQ_TRACE_COMPLEX | ONLY_BLOCKING */
    float    project_down;  /* along -up */
    float    project_up;    /* along +up */
    float    extent_x;
    float    extent_y;
    float    extent_z;
    float    post_projection_vertical_offset; /* added along up after projection */
    uint32_t _pad0;
} ages_envq_trace;
AGES_ASSERT_SIZE(ages_envq_trace, 48);

/* FEnvDirection: a direction from context `from` to context `to`, or the
 * forward direction of context `rotation`'s rotation. */
typedef struct ages_envq_direction {
    int32_t  mode;     /* AGES_ENVQ_DIR_* */
    uint32_t from;     /* context id */
    uint32_t to;       /* context id */
    uint32_t rotation; /* context id */
} ages_envq_direction;
AGES_ASSERT_SIZE(ages_envq_direction, 16);

/* ---- generators ---------------------------------------------------------------- */
#define AGES_ENVQ_GEN_SIMPLE_GRID      0 /* UEnvQueryGenerator_SimpleGrid */
#define AGES_ENVQ_GEN_DONUT            1 /* UEnvQueryGenerator_Donut */
#define AGES_ENVQ_GEN_ON_CIRCLE        2 /* UEnvQueryGenerator_OnCircle */
#define AGES_ENVQ_GEN_CONE             3 /* UEnvQueryGenerator_Cone */
#define AGES_ENVQ_GEN_CURRENT_LOCATION 4 /* UEnvQueryGenerator_CurrentLocation */
#define AGES_ENVQ_GEN_PATHING_GRID     5 /* UEnvQueryGenerator_PathingGrid */
#define AGES_ENVQ_GEN_ENTITIES         6 /* UEnvQueryGenerator_ActorsOfClass: class -> category tag */
#define AGES_ENVQ_GEN_PERCEIVED        7 /* UEnvQueryGenerator_PerceivedActors */
#define AGES_ENVQ_GEN_COMPOSITE        8 /* UEnvQueryGenerator_Composite */
#define AGES_ENVQ_GEN_CONTEXT_ITEMS    9 /* ours: every value of a host context becomes an item
                                            (replaces UEnvQueryGenerator_BlueprintBase) */
#define AGES_ENVQ_GEN_KIND_COUNT      10

/* ages_envq_generator_desc.flags */
#define AGES_ENVQ_GEN_AUTO_SORT_TESTS     1u  /* bAutoSortTests (5.9 default: set) */
#define AGES_ENVQ_GEN_DEFINE_ARC          2u  /* donut, on-circle: bDefineArc */
#define AGES_ENVQ_GEN_SPIRAL              4u  /* donut: bUseSpiralPattern */
#define AGES_ENVQ_GEN_INCLUDE_CONTEXT     8u  /* cone: bIncludeContextLocation */
#define AGES_ENVQ_GEN_IGNORE_CONTEXT_ENTITIES 16u /* on-circle: bIgnoreAnyContextActorsWhenGeneratingCircle */
#define AGES_ENVQ_GEN_KNOWN_ACTORS        32u /* perceived: bIncludeKnownActors (5.9 default: set) */
#define AGES_ENVQ_GEN_ALLOW_MIXED_TYPES   64u /* composite: bAllowDifferentItemTypes (item_type forced) */

/* Slots of ages_envq_generator_desc.v per kind (5.9 defaults in cm/degrees as
 * authored; the binding converts degrees to radians and cm to host units):
 *   SIMPLE_GRID:  v[0] grid half size (GridSize, 500), v[1] space between (100)
 *   PATHING_GRID: as SIMPLE_GRID (1000, 100), v[2] path to item (bool, true),
 *                 v[3] scan range multiplier (1.5); projection must be NAVIGATION
 *   DONUT:        v[0] inner radius (300), v[1] outer radius (1000), v[2] rings (int, 3),
 *                 v[3] points per ring (int, 8), v[4] space between points (50),
 *                 v[5] arc angle (radians, 2*pi); spacing = AGES_ENVQ_SPACING_*
 *   ON_CIRCLE:    v[0] radius (1000), v[1] space between (50), v[2] number of points (int, 8),
 *                 v[3] arc angle (radians, 2*pi), v[4] center offset along up (0),
 *                 v[5] arc direction offset (radians, 0); trace = TraceData (NAVIGATION)
 *   CONE:         v[0] aligned points distance (100), v[1] cone angle (radians, pi/2),
 *                 v[2] angle step (radians, 10 deg), v[3] range (1000)
 *   ENTITIES:     v[0] only within radius (bool), v[1] search radius (500); category = tag id
 *   PERCEIVED:    v[0] search radius (0 = any); category = sense id (AGES_ENVQ_SENSE_*,
 *                 -1 = every sense); center = listener context (entity values)
 *   CURRENT_LOCATION, CONTEXT_ITEMS: none (center = the context)
 *   COMPOSITE:    children = generator indices [first_child, first_child + child_count) */
#define AGES_ENVQ_GEN_VALUES 8u
typedef struct ages_envq_generator_desc {
    int32_t  kind;          /* AGES_ENVQ_GEN_* */
    int32_t  item_type;     /* AGES_ENVQ_ITEM_*: fixed per kind, except COMPOSITE with ALLOW_MIXED_TYPES */
    uint32_t flags;         /* AGES_ENVQ_GEN_* */
    int32_t  normalization; /* AGES_ENVQ_NORMALIZE_* */
    uint32_t center;        /* context id: GenerateAround / Center / CircleCenter / CenterActor /
                               QueryContext / SearchCenter / ListenerContext */
    int32_t  spacing;       /* AGES_ENVQ_SPACING_* (donut, on-circle) */
    ages_envq_direction arc; /* ArcDirection (donut, on-circle) */
    int32_t  category;      /* ENTITIES: category tag id; PERCEIVED: sense id or -1 */
    uint32_t first_child;   /* COMPOSITE */
    uint32_t child_count;   /* COMPOSITE */
    uint32_t _pad0;
    ages_envq_value v[8];   /* see the slot table above */
    ages_envq_trace projection; /* ProjectionData (projected-point generators) */
    ages_envq_trace trace;      /* ON_CIRCLE TraceData */
} ages_envq_generator_desc;
AGES_ASSERT_SIZE(ages_envq_generator_desc, 216);

/* ---- tests ---------------------------------------------------------------------- */
#define AGES_ENVQ_TEST_DISTANCE          0 /* UEnvQueryTest_Distance */
#define AGES_ENVQ_TEST_DOT               1 /* UEnvQueryTest_Dot */
#define AGES_ENVQ_TEST_TRACE             2 /* UEnvQueryTest_Trace (host query) */
#define AGES_ENVQ_TEST_OVERLAP           3 /* UEnvQueryTest_Overlap (host query) */
#define AGES_ENVQ_TEST_PROJECT           4 /* UEnvQueryTest_Project (host query; moves point items) */
#define AGES_ENVQ_TEST_PATHFINDING       5 /* UEnvQueryTest_Pathfinding (host query) */
#define AGES_ENVQ_TEST_PATHFINDING_BATCH 6 /* UEnvQueryTest_PathfindingBatch (host query) */
#define AGES_ENVQ_TEST_VOLUME            7 /* UEnvQueryTest_Volume (host query) */
#define AGES_ENVQ_TEST_TAGS              8 /* UEnvQueryTest_GameplayTags */
#define AGES_ENVQ_TEST_HOST              9 /* ours: a host-computed float or bool per item */
#define AGES_ENVQ_TEST_KIND_COUNT       10

#define AGES_ENVQ_DISTANCE_3D    0 /* EEnvTestDistance */
#define AGES_ENVQ_DISTANCE_2D    1 /* horizontal (orthogonal to up) */
#define AGES_ENVQ_DISTANCE_Z     2 /* signed, along up: context minus item */
#define AGES_ENVQ_DISTANCE_ABS_Z 3

#define AGES_ENVQ_DOT_3D 0 /* EEnvTestDot */
#define AGES_ENVQ_DOT_2D 1 /* heading: cosine of the angle about up */

#define AGES_ENVQ_PATH_EXIST  0 /* EEnvTestPathfinding: bool */
#define AGES_ENVQ_PATH_COST   1 /* float */
#define AGES_ENVQ_PATH_LENGTH 2 /* float */

/* ages_envq_test_desc.flags */
#define AGES_ENVQ_TEST_DEFINE_REFERENCE   1u /* bDefineReferenceValue */
#define AGES_ENVQ_TEST_ABSOLUTE_VALUE     2u /* dot: bAbsoluteValue */
#define AGES_ENVQ_TEST_REJECT_INCOMPATIBLE 4u /* tags: bRejectIncompatibleItems (items without tags fail) */
#define AGES_ENVQ_TEST_SKIP_QUERIER       8u /* overlap: bSkipOverlapQuerier */
#define AGES_ENVQ_TEST_BOOL_RESULT       16u /* host test: the host returns a bool, not a float */

/* Slots of ages_envq_test_desc.v per kind:
 *   TRACE:             v[0] trace from context (bool), v[1] item height offset, v[2] context height offset
 *   PATHFINDING(_BATCH): v[0] path from context (bool), v[1] skip unreachable (bool, true),
 *                      v[2] scan range multiplier (batch only, 1.5)
 *   others:            none
 * Cost defaults (AGES_ENVQ_COST_DEFAULT), as each 5.9 test's constructor sets
 * them: DISTANCE, DOT, TAGS low; PROJECT medium; VOLUME medium (high in 5.9
 * when it falls back to a volume class; ours always names a host volume set);
 * TRACE, OVERLAP, PATHFINDING, PATHFINDING_BATCH high; HOST (ours) high.
 * Bool tests (5.9 SetWorkOnFloatValues(false)): TRACE, OVERLAP, PROJECT, VOLUME,
 * TAGS, PATHFINDING with PATH_EXIST, HOST with AGES_ENVQ_TEST_BOOL_RESULT. */
typedef struct ages_envq_test_desc {
    int32_t  kind;              /* AGES_ENVQ_TEST_* */
    int32_t  mode;              /* DISTANCE_*, DOT_*, PATH_*; 0 otherwise */
    int32_t  purpose;           /* AGES_ENVQ_PURPOSE_* (5.9 default FILTER_AND_SCORE) */
    int32_t  filter_type;       /* AGES_ENVQ_FILTER_* (5.9 default RANGE; bool tests use MATCH) */
    int32_t  cost;              /* AGES_ENVQ_COST_* or AGES_ENVQ_COST_DEFAULT */
    int32_t  score_equation;    /* AGES_ENVQ_SCORE_* (5.9 default LINEAR) */
    int32_t  clamp_min_type;    /* AGES_ENVQ_CLAMP_* */
    int32_t  clamp_max_type;    /* AGES_ENVQ_CLAMP_* */
    int32_t  normalization_type;/* AGES_ENVQ_NORMALIZATION_* */
    int32_t  context_filter_op; /* AGES_ENVQ_CONTEXT_FILTER_* */
    int32_t  context_score_op;  /* AGES_ENVQ_CONTEXT_SCORE_* */
    uint32_t flags;             /* AGES_ENVQ_TEST_* */
    uint32_t context;           /* DistanceTo / trace Context / path Context / overlap: unused */
    uint32_t host_test;         /* HOST: host test id; VOLUME: host volume set id */
    ages_envq_value bool_value;     /* BoolValue (default true) */
    ages_envq_value float_min;      /* FloatValueMin */
    ages_envq_value float_max;      /* FloatValueMax */
    ages_envq_value clamp_min;      /* ScoreClampMin */
    ages_envq_value clamp_max;      /* ScoreClampMax */
    ages_envq_value scoring_factor; /* ScoringFactor (default 1; negative prefers lesser values) */
    ages_envq_value reference;      /* ReferenceValue (with AGES_ENVQ_TEST_DEFINE_REFERENCE) */
    ages_envq_value v[4];           /* see the slot table above */
    ages_envq_direction line_a;     /* DOT: LineA */
    ages_envq_direction line_b;     /* DOT: LineB */
    ages_envq_trace trace;          /* TRACE: TraceData; PROJECT: ProjectionData;
                                       OVERLAP: shape (AGES_ENVQ_OVERLAP_*), extents, channel, flags */
    ages_vec3 overlap_offset;       /* OVERLAP: ShapeOffset, in host axes */
    uint32_t _pad0;
    const void* tag_query;          /* TAGS: compiled query blob (ages_tags query_build); copied */
    uint64_t    tag_query_size;
} ages_envq_test_desc;
AGES_ASSERT_SIZE(ages_envq_test_desc, 256);

/* ---- templates (UEnvQuery: options, each a generator plus tests) --------------- */
typedef struct ages_envq_option_desc {
    uint32_t generator;  /* index into generators: the option's root generator */
    uint32_t first_test; /* tests [first_test, first_test + test_count), in authored order (TestOrder) */
    uint32_t test_count;
    uint32_t _pad0;
} ages_envq_option_desc;
AGES_ASSERT_SIZE(ages_envq_option_desc, 16);

#define AGES_ENVQ_MAX_OPTIONS    32u
#define AGES_ENVQ_MAX_GENERATORS 64u
#define AGES_ENVQ_MAX_TESTS      64u  /* per template */
#define AGES_ENVQ_DEFAULT_MAX_ITEMS 4096u

typedef struct ages_envq_template_desc {
    uint32_t size; uint32_t version;     /* AGES_ENVQ_TEMPLATE_DESC_VERSION */
    uint32_t option_count;               /* 1..AGES_ENVQ_MAX_OPTIONS */
    uint32_t generator_count;            /* 1..AGES_ENVQ_MAX_GENERATORS */
    uint32_t test_count;                 /* 0..AGES_ENVQ_MAX_TESTS */
    uint32_t max_items;                  /* cap on generated items per run, 0 = default */
    const ages_envq_option_desc*    options;
    const ages_envq_generator_desc* generators;
    const ages_envq_test_desc*      tests;
    const char* name;                    /* UTF-8 debug name, may be null; copied */
} ages_envq_template_desc;
#define AGES_ENVQ_TEMPLATE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_envq_template_desc, 56);

/* ---- perception: senses (UAISense_*) and their configs (UAISenseConfig_*) ------ */
#define AGES_ENVQ_SENSE_SIGHT      0
#define AGES_ENVQ_SENSE_HEARING    1
#define AGES_ENVQ_SENSE_TOUCH      2
#define AGES_ENVQ_SENSE_DAMAGE     3
#define AGES_ENVQ_SENSE_TEAM       4
#define AGES_ENVQ_SENSE_PREDICTION 5
#define AGES_ENVQ_SENSE_HOST       6 /* UAISense_Blueprint: stimuli reported by host code */
#define AGES_ENVQ_SENSE_COUNT      7

/* Team attitude (ETeamAttitude) and the affiliation filter bits built from it. */
#define AGES_ENVQ_ATTITUDE_FRIENDLY 0
#define AGES_ENVQ_ATTITUDE_NEUTRAL  1
#define AGES_ENVQ_ATTITUDE_HOSTILE  2
#define AGES_ENVQ_DETECT_FRIENDLIES (1u << AGES_ENVQ_ATTITUDE_FRIENDLY)
#define AGES_ENVQ_DETECT_NEUTRALS   (1u << AGES_ENVQ_ATTITUDE_NEUTRAL)
#define AGES_ENVQ_DETECT_ENEMIES    (1u << AGES_ENVQ_ATTITUDE_HOSTILE)
#define AGES_ENVQ_DETECT_ALL        7u
#define AGES_ENVQ_NO_TEAM 255u /* FGenericTeamId::NoTeam */

/* Notify types (EAISenseNotifyType) */
#define AGES_ENVQ_NOTIFY_ON_EVERY_PERCEPTION 0
#define AGES_ENVQ_NOTIFY_ON_PERCEPTION_CHANGE 1

/* One sense on a listener. Sight uses every field; the others use max_age,
 * enabled and affiliation (hearing also range). 5.9 notify types: sight
 * notifies on change; the others on every perception. */
typedef struct ages_envq_sense_config {
    float    max_age;              /* MaxAge: seconds until a stimulus expires, 0 = never */
    uint32_t enabled;              /* bStartsEnabled */
    uint32_t affiliation;          /* AGES_ENVQ_DETECT_* (DetectionByAffiliation) */
    float    range;                /* sight: SightRadius; hearing: HearingRange */
    float    lose_range;           /* sight: LoseSightRadius (>= range) */
    float    peripheral_half_angle;/* sight: PeripheralVisionAngleDegrees as radians, 0..pi */
    float    auto_success_range;   /* sight: AutoSuccessRangeFromLastSeenLocation, < 0 = off */
    float    backward_offset;      /* sight: PointOfViewBackwardOffset */
    float    near_clip_radius;     /* sight: NearClippingRadius */
    uint32_t _pad0;
} ages_envq_sense_config;
AGES_ASSERT_SIZE(ages_envq_sense_config, 40);

/* ages_envq_listener_config.flags */
#define AGES_ENVQ_LISTENER_FORGET_STALE 1u /* AIPerceptionSystem bForgetStaleActors */

/* A listener's senses (UAIPerceptionComponent SensesConfig + DominantSense). */
typedef struct ages_envq_listener_config {
    uint32_t size; uint32_t version;   /* AGES_ENVQ_LISTENER_CONFIG_VERSION */
    int32_t  dominant_sense;           /* AGES_ENVQ_SENSE_*, -1 = none */
    uint32_t flags;                    /* AGES_ENVQ_LISTENER_* */
    ages_envq_sense_config senses[7];  /* indexed by AGES_ENVQ_SENSE_*; enabled = 0 for unused senses */
} ages_envq_listener_config;
#define AGES_ENVQ_LISTENER_CONFIG_VERSION 1u
AGES_ASSERT_SIZE(ages_envq_listener_config, 16 + 7 * 40);

AGES_END_C

#endif /* AGES_EPIC_ENVQ_DEFS_H */
