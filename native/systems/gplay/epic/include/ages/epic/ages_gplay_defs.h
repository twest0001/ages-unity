// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/WorldConditions/Source/WorldConditions/Public/{WorldConditionTypes.h,
//           WorldConditionQuery.h} (EWorldConditionResultValue, EWorldConditionOperator,
//           EWorldConditionContextDataType, MaxExpressionDepth);
//           Engine/Plugins/Experimental/GameplayTargetingSystem/Source (ETargetingAOEShape, ETargetingTraceType
//           and the selection, filter and sort task properties);
//           Engine/Plugins/Runtime/GameplayInteractions/Source (EGameplayInteractionTaskModify,
//           EGameplayInteractionTaskTrigger, EGameplayInteractionModifyGameplayTagOperation,
//           EGameplayInteractionSlotReferenceType and the StateTree task properties);
//           Engine/Plugins/Runtime/PropertyBindingUtils/Source/PropertyBindingUtils/Public/
//           {PropertyBindingPath.h (EPropertyCopyType), PropertyBindingTypes.h (EPropertyCompatibility)}
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

/* Cooked asset layouts of the "gplay" system (native/systems/gplay/include/ages/ages_gplay.h).
 * All blobs are little-endian, 4-byte aligned, and untrusted: asset_register validates every
 * count, offset, index and enum (AGES_ERR_CORRUPT_DATA). Sections follow the header in the
 * order listed, with no gaps; total_size is exactly their sum. */
#ifndef AGES_EPIC_GPLAY_DEFS_H
#define AGES_EPIC_GPLAY_DEFS_H

#include "ages/ages_gplay.h"

AGES_BEGIN_C

#define AGES_GPLAY_ASSET_VERSION 1u

/* ---- condition query ('AGCQ') ----------------------------------------------
 * [header][ages_gplay_cond_slot_def[slot_count]][ages_gplay_cond_def[condition_count]]
 * [uint8 blobs[blob_size], zero-padded to 4]: AGTQ tag queries and UTF-8 names. */
#define AGES_GPLAY_COND_MAGIC AGES_FOURCC('A','G','C','Q')

/* EWorldConditionResultValue */
#define AGES_GPLAY_COND_IS_FALSE 0u
#define AGES_GPLAY_COND_IS_TRUE  1u
#define AGES_GPLAY_COND_INVALID  2u /* needs to be recalculated */

/* EWorldConditionOperator. COPY is set on the first condition by initialisation. */
#define AGES_GPLAY_COND_OP_AND  0u
#define AGES_GPLAY_COND_OP_OR   1u
#define AGES_GPLAY_COND_OP_COPY 2u

/* EWorldConditionContextDataType */
#define AGES_GPLAY_COND_SLOT_DYNAMIC    0u
#define AGES_GPLAY_COND_SLOT_PERSISTENT 1u

/* MaxExpressionDepth */
#define AGES_GPLAY_COND_MAX_EXPRESSION_DEPTH 4u

/* Condition kinds (a closed set that replaces the original's condition structs). */
#define AGES_GPLAY_COND_TAG_QUERY     1u /* AGTQ blob over slot_a (TAGS) */
#define AGES_GPLAY_COND_TAG_MATCH     2u /* slot_a (TAGS) against value; AGES_GPLAY_MATCH_* flags */
#define AGES_GPLAY_COND_COMPARE       3u /* slot_a compare_op value */
#define AGES_GPLAY_COND_COMPARE_SLOTS 4u /* slot_a compare_op slot_b */
#define AGES_GPLAY_COND_HOST          5u /* slot_a (BOOL), set by the host */

#define AGES_GPLAY_MATCH_ALL   1u /* else any */
#define AGES_GPLAY_MATCH_EXACT 2u /* parents of a tag do not count */

#define AGES_GPLAY_COMPARE_LT 1u
#define AGES_GPLAY_COMPARE_LE 2u
#define AGES_GPLAY_COMPARE_EQ 3u
#define AGES_GPLAY_COMPARE_NE 4u
#define AGES_GPLAY_COMPARE_GE 5u
#define AGES_GPLAY_COMPARE_GT 6u

typedef struct ages_gplay_cond_header {
    uint32_t magic;           /* AGES_GPLAY_COND_MAGIC */
    uint32_t version;         /* AGES_GPLAY_ASSET_VERSION */
    uint32_t total_size;
    uint32_t slot_count;      /* <= AGES_GPLAY_MAX_CONTEXT_SLOTS */
    uint32_t condition_count; /* <= AGES_GPLAY_MAX_CONDITIONS */
    uint32_t blob_size;
} ages_gplay_cond_header;
AGES_ASSERT_SIZE(ages_gplay_cond_header, 24);

typedef struct ages_gplay_cond_slot_def {
    uint32_t value_type;  /* AGES_GPLAY_VALUE_* (TAGS covers TAGS_REF) */
    uint32_t data_type;   /* AGES_GPLAY_COND_SLOT_* */
    uint32_t name_offset; /* into blobs */
    uint32_t name_size;   /* bytes, no NUL */
} ages_gplay_cond_slot_def;
AGES_ASSERT_SIZE(ages_gplay_cond_slot_def, 16);

typedef struct ages_gplay_cond_def {
    uint32_t kind;             /* AGES_GPLAY_COND_TAG_QUERY .. HOST */
    uint32_t op;               /* AGES_GPLAY_COND_OP_AND or OR */
    uint32_t expression_depth; /* authored, clamped to MAX_EXPRESSION_DEPTH - 1 */
    uint32_t invert;           /* 0 or 1 */
    uint32_t slot_a;
    uint32_t slot_b;
    uint32_t compare_op;       /* AGES_GPLAY_COMPARE_* */
    uint32_t flags;            /* AGES_GPLAY_MATCH_* */
    uint32_t words[8];         /* constant: as ages_gplay_value.words */
    uint32_t tag_count;        /* TAG_MATCH: ids in words */
    uint32_t query_offset;     /* into blobs */
    uint32_t query_size;
} ages_gplay_cond_def;
AGES_ASSERT_SIZE(ages_gplay_cond_def, 76);

/* ---- targeting preset ('AGTP') ---------------------------------------------
 * [header][ages_gplay_target_task_def[task_count]][uint32 tag_ids[tag_count]] */
#define AGES_GPLAY_TARGET_MAGIC AGES_FOURCC('A','G','T','P')

/* ETargetingAOEShape */
#define AGES_GPLAY_AOE_BOX              0u
#define AGES_GPLAY_AOE_CYLINDER         1u
#define AGES_GPLAY_AOE_SPHERE           2u
#define AGES_GPLAY_AOE_CAPSULE          3u
#define AGES_GPLAY_AOE_SOURCE_COMPONENT 4u

/* ETargetingTraceType */
#define AGES_GPLAY_TRACE_LINE    0u
#define AGES_GPLAY_TRACE_SPHERE  1u
#define AGES_GPLAY_TRACE_CAPSULE 2u
#define AGES_GPLAY_TRACE_BOX     3u

#define AGES_GPLAY_TASK_SELECT_AOE      1u
#define AGES_GPLAY_TASK_SELECT_TRACE    2u
#define AGES_GPLAY_TASK_SELECT_SOURCE   3u /* the source actor */
#define AGES_GPLAY_TASK_SELECT_HOST     4u
#define AGES_GPLAY_TASK_FILTER_CLASS    5u /* required and ignored class tags */
#define AGES_GPLAY_TASK_FILTER_HOST     6u /* BasicFilterTemplate and simple host filters */
#define AGES_GPLAY_TASK_SORT_DISTANCE   7u
#define AGES_GPLAY_TASK_SORT_HOST       8u

#define AGES_GPLAY_TASKF_IGNORE_SOURCE     1u
#define AGES_GPLAY_TASKF_IGNORE_INSTIGATOR 2u
#define AGES_GPLAY_TASKF_ASCENDING         4u /* sorts */
#define AGES_GPLAY_TASKF_RELATIVE_OFFSET   8u /* offset is in the source's frame */
#define AGES_GPLAY_TASKF_MULTI            16u /* traces */
#define AGES_GPLAY_TASKF_COMPLEX          32u
#define AGES_GPLAY_TASKF_DISTANCE_TO_COLLIDER 64u /* distance sort */

typedef struct ages_gplay_target_header {
    uint32_t magic;      /* AGES_GPLAY_TARGET_MAGIC */
    uint32_t version;
    uint32_t total_size;
    uint32_t task_count; /* 1..AGES_GPLAY_MAX_TARGET_TASKS */
    uint32_t tag_count;
    uint32_t flags;      /* 0 */
} ages_gplay_target_header;
AGES_ASSERT_SIZE(ages_gplay_target_header, 24);

/* Vectors are authored as (forward, right, up) and mapped through ages_space;
 * lengths are in host units; angles are radians. */
typedef struct ages_gplay_target_task_def {
    uint32_t type;          /* AGES_GPLAY_TASK_SELECT_* .. SORT_* */
    uint32_t flags;         /* AGES_GPLAY_TASKF_* */
    uint32_t shape;         /* AGES_GPLAY_AOE_* or AGES_GPLAY_TRACE_* */
    uint32_t filter_id;     /* host collision filter */
    uint32_t host_kind;     /* host tasks; SOURCE_COMPONENT shape: ages_name_id of the component tag */
    float offset[3];        /* from the source location */
    float rotation[3];      /* yaw, pitch, roll offset */
    float half_extents[3];  /* box */
    float radius;
    float half_height;
    float length;           /* traces */
    float direction[3];     /* traces: explicit direction; zero = the request's aim */
    uint32_t required_begin, required_count; /* FILTER_CLASS: into tag_ids */
    uint32_t ignored_begin, ignored_count;
} ages_gplay_target_task_def;
AGES_ASSERT_SIZE(ages_gplay_target_task_def, 96);

/* ---- interaction ('AGIA') --------------------------------------------------
 * [header][ages_gplay_interaction_task_def[task_count]] */
#define AGES_GPLAY_INTERACTION_MAGIC AGES_FOURCC('A','G','I','A')

#define AGES_GPLAY_INTERACTION_BEHAVIOR 1u /* trigger behavior_def_id */
#define AGES_GPLAY_INTERACTION_HSM      2u /* start state machine hsm_asset_id */

/* EGameplayInteractionTaskModify */
#define AGES_GPLAY_MODIFY_ON_ENTER_UNDO_ON_EXIT 0u
#define AGES_GPLAY_MODIFY_ON_ENTER              1u
#define AGES_GPLAY_MODIFY_ON_EXIT               2u
#define AGES_GPLAY_MODIFY_ON_EXIT_FAILED        3u
#define AGES_GPLAY_MODIFY_ON_EXIT_SUCCEEDED     4u

/* EGameplayInteractionTaskTrigger (SEND_SLOT_EVENT) */
#define AGES_GPLAY_TRIGGER_ON_ENTER          0u
#define AGES_GPLAY_TRIGGER_ON_EXIT           1u
#define AGES_GPLAY_TRIGGER_ON_EXIT_FAILED    2u
#define AGES_GPLAY_TRIGGER_ON_EXIT_SUCCEEDED 3u

/* EGameplayInteractionModifyGameplayTagOperation */
#define AGES_GPLAY_TAG_OP_ADD    0u
#define AGES_GPLAY_TAG_OP_REMOVE 1u

/* EGameplayInteractionSlotReferenceType */
#define AGES_GPLAY_SLOT_BY_ACTIVITY_TAG 0u
#define AGES_GPLAY_SLOT_BY_LINK_TAG     1u

#define AGES_GPLAY_ITASK_MODIFY_SLOT_TAG   1u
#define AGES_GPLAY_ITASK_SEND_SLOT_EVENT   2u
#define AGES_GPLAY_ITASK_SET_SLOT_ENABLED  3u
#define AGES_GPLAY_ITASK_LISTEN_SLOT_EVENT 4u /* each slot event becomes a state machine event with its tag as id */
#define AGES_GPLAY_ITASK_SYNC_TAG_STATE    5u
#define AGES_GPLAY_ITASK_SYNC_TAG_TRANSITION 6u
#define AGES_GPLAY_ITASK_FIND_SLOT         7u

#define AGES_GPLAY_ITASKF_EXTERNAL_STOP_IS_FAILURE 1u /* bHandleExternalStopAsFailure */
#define AGES_GPLAY_ITASKF_ENABLE                   2u /* SET_SLOT_ENABLED: enable, else disable */

typedef struct ages_gplay_interaction_header {
    uint32_t magic;      /* AGES_GPLAY_INTERACTION_MAGIC */
    uint32_t version;
    uint32_t total_size;
    uint32_t task_count;
    uint32_t flags;      /* exactly one of AGES_GPLAY_INTERACTION_* */
    uint32_t _pad0;
    uint64_t behavior_def_id;
    uint64_t hsm_asset_id;
} ages_gplay_interaction_header;
AGES_ASSERT_SIZE(ages_gplay_interaction_header, 40);

typedef struct ages_gplay_interaction_task_def {
    uint32_t task_kind;   /* the state machine's host task kind; unique in the asset */
    uint32_t type;        /* AGES_GPLAY_ITASK_* */
    uint32_t policy;      /* AGES_GPLAY_MODIFY_*; SEND_SLOT_EVENT: AGES_GPLAY_TRIGGER_* */
    uint32_t tag_op;      /* AGES_GPLAY_TAG_OP_* */
    uint32_t flags;       /* AGES_GPLAY_ITASKF_* */
    uint32_t tag;         /* tag to modify or send, sync from or monitor, or FindSlot's tag */
    uint32_t tag_to;      /* sync tasks: second tag */
    uint32_t event_id;    /* sync tasks: state machine event to post */
    uint32_t reference;   /* AGES_GPLAY_SLOT_BY_* */
    uint32_t target_find_kind; /* act on the slot a FIND_SLOT task (its task_kind) found; 0 = the session's slot */
    uint32_t out_param;   /* FIND_SLOT: state machine parameter index */
} ages_gplay_interaction_task_def;
AGES_ASSERT_SIZE(ages_gplay_interaction_task_def, 44);
/* A SEND_SLOT_EVENT's command payload is 0: the host maps the tag to its own data. */

/* ---- smart object definition mirror ('AGOD') -------------------------------
 * [header][ages_gplay_object_slot_def[slot_count]][ages_gplay_slot_link_def[link_count]] */
#define AGES_GPLAY_OBJECT_MAGIC AGES_FOURCC('A','G','O','D')

typedef struct ages_gplay_object_header {
    uint32_t magic;      /* AGES_GPLAY_OBJECT_MAGIC */
    uint32_t version;
    uint32_t total_size;
    uint32_t slot_count; /* <= AGES_GPLAY_MAX_SESSION_SLOTS */
    uint32_t link_count;
    uint32_t flags;      /* 0 */
} ages_gplay_object_header;
AGES_ASSERT_SIZE(ages_gplay_object_header, 24);

typedef struct ages_gplay_object_slot_def {
    ages_tag_set activity_tags;
    uint32_t link_begin, link_count;
} ages_gplay_object_slot_def;
AGES_ASSERT_SIZE(ages_gplay_object_slot_def, 40);

typedef struct ages_gplay_slot_link_def {
    uint32_t tag;
    uint32_t slot;
} ages_gplay_slot_link_def;
AGES_ASSERT_SIZE(ages_gplay_slot_link_def, 8);

/* ---- copy batch ('AGBB') ---------------------------------------------------
 * [header][ages_gplay_bind_copy_def[copy_count]] */
#define AGES_GPLAY_BIND_MAGIC AGES_FOURCC('A','G','B','B')

/* Value types of flat blocks. */
#define AGES_GPLAY_BIND_TYPE_BOOL   1u /* 1 byte */
#define AGES_GPLAY_BIND_TYPE_BYTE   2u
#define AGES_GPLAY_BIND_TYPE_INT32  3u
#define AGES_GPLAY_BIND_TYPE_UINT32 4u
#define AGES_GPLAY_BIND_TYPE_INT64  5u
#define AGES_GPLAY_BIND_TYPE_FLOAT  6u
#define AGES_GPLAY_BIND_TYPE_DOUBLE 7u
#define AGES_GPLAY_BIND_TYPE_PLAIN  8u /* copied as bytes */

/* EPropertyCompatibility */
#define AGES_GPLAY_BIND_INCOMPATIBLE 0u
#define AGES_GPLAY_BIND_COMPATIBLE   1u
#define AGES_GPLAY_BIND_PROMOTABLE   2u

/* EPropertyCopyType, same numbering; only the types listed apply to flat blocks.
 * Float and double to integer saturate and NaN gives 0 (a documented deviation:
 * the original's conversion is undefined for those inputs). */
#define AGES_GPLAY_COPY_NONE                 0u
#define AGES_GPLAY_COPY_PLAIN                1u
#define AGES_GPLAY_COPY_BOOL                 3u
#define AGES_GPLAY_COPY_BOOL_TO_BYTE         9u
#define AGES_GPLAY_COPY_BOOL_TO_INT32       10u
#define AGES_GPLAY_COPY_BOOL_TO_UINT32      11u
#define AGES_GPLAY_COPY_BOOL_TO_INT64       12u
#define AGES_GPLAY_COPY_BOOL_TO_FLOAT       13u
#define AGES_GPLAY_COPY_BOOL_TO_DOUBLE      14u
#define AGES_GPLAY_COPY_BYTE_TO_INT32       15u
#define AGES_GPLAY_COPY_BYTE_TO_UINT32      16u
#define AGES_GPLAY_COPY_BYTE_TO_INT64       17u
#define AGES_GPLAY_COPY_BYTE_TO_FLOAT       18u
#define AGES_GPLAY_COPY_BYTE_TO_DOUBLE      19u
#define AGES_GPLAY_COPY_INT32_TO_INT64      20u
#define AGES_GPLAY_COPY_INT32_TO_FLOAT      21u
#define AGES_GPLAY_COPY_INT32_TO_DOUBLE     22u
#define AGES_GPLAY_COPY_UINT32_TO_INT64     23u
#define AGES_GPLAY_COPY_UINT32_TO_FLOAT     24u
#define AGES_GPLAY_COPY_UINT32_TO_DOUBLE    25u
#define AGES_GPLAY_COPY_FLOAT_TO_INT32      26u
#define AGES_GPLAY_COPY_FLOAT_TO_INT64      27u
#define AGES_GPLAY_COPY_FLOAT_TO_DOUBLE     28u
#define AGES_GPLAY_COPY_DOUBLE_TO_INT32     29u
#define AGES_GPLAY_COPY_DOUBLE_TO_INT64     30u
#define AGES_GPLAY_COPY_DOUBLE_TO_FLOAT     31u

typedef struct ages_gplay_bind_header {
    uint32_t magic;       /* AGES_GPLAY_BIND_MAGIC */
    uint32_t version;
    uint32_t total_size;
    uint32_t copy_count;
    uint32_t block_count; /* 1..AGES_GPLAY_MAX_BIND_BLOCKS */
    uint32_t flags;       /* 0 */
} ages_gplay_bind_header;
AGES_ASSERT_SIZE(ages_gplay_bind_header, 24);

typedef struct ages_gplay_bind_copy_def {
    uint32_t src_block, dst_block;
    uint32_t src_offset, dst_offset;
    uint32_t copy_type;   /* AGES_GPLAY_COPY_* */
    uint32_t size;        /* PLAIN: bytes; else 0 */
} ages_gplay_bind_copy_def;
AGES_ASSERT_SIZE(ages_gplay_bind_copy_def, 24);

AGES_END_C

#endif /* AGES_EPIC_GPLAY_DEFS_H */
