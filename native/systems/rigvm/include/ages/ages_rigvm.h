/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_rigvm.h - ages_rigvm: node graphs that drive a character rig.
 *
 * Lead-owned contract (docs/systems/rigvm/DESIGN.md). Append-only within API
 * major 1. This header is our own code. The library behind it ports the 5.9 rig
 * VM's execution semantics and rig units from Unreal Engine source; those files
 * live in native/systems/rigvm/epic/ under the Unreal Engine EULA.
 *
 * Model: a HIERARCHY holds bones, nulls, controls and curves. A PROGRAM is a
 * compiled graph. An INSTANCE binds one program to one hierarchy and owns the
 * graph variables, node state, control values and element transforms.
 *
 * Threads: MAIN, READ and RANGE as in docs/ARCHITECTURE.md section 4. Poses,
 * units, axes and name ids follow ages_anim_types.h.
 */
#ifndef AGES_RIGVM_H
#define AGES_RIGVM_H

#include "ages/ages_anim_types.h"

AGES_BEGIN_C

#define AGES_RIGVM_SYSTEM_NAME  "rigvm"
#define AGES_RIGVM_API_MAJOR    1u
#define AGES_RIGVM_API_MINOR    0u
#define AGES_RIGVM_STATE_SCHEMA 1u

#define AGES_ERR_RIGVM_LIMIT    -100 /* instruction, depth or loop limit hit */
#define AGES_ERR_RIGVM_COMPILE  -101 /* the graph has errors; see diagnostics */

#define AGES_ASSET_RIGVM_HIERARCHY AGES_FOURCC('A','G','H','R')
#define AGES_ASSET_RIGVM_PROGRAM   AGES_FOURCC('A','G','P','G')
#define AGES_RIGVM_HIERARCHY_BLOB_VERSION 1u
#define AGES_RIGVM_PROGRAM_BLOB_VERSION   1u

#define AGES_RIGVM_CHUNK_INSTANCES AGES_FOURCC('V','M','I','N') /* REQUIRED */

#define AGES_RIGVM_MAX_ELEMENTS        4096u
#define AGES_RIGVM_MAX_NODES           8192u
#define AGES_RIGVM_MAX_PINS              32u  /* per node */
#define AGES_RIGVM_MAX_VARIABLES        512u
#define AGES_RIGVM_MAX_SLICE           1024u  /* iterations of one loop */
#define AGES_RIGVM_DEFAULT_SLICE         16u
#define AGES_RIGVM_MAX_DEPTH             64u  /* nested ranges and entries */
#define AGES_RIGVM_DEFAULT_INSTRUCTIONS 1000000u /* per evaluation */
#define AGES_RIGVM_VALUE_WORDS           12u  /* largest value: a transform */

/* ---- value types ------------------------------------------------------------ *
 * A value crosses the ABI as up to 12 32-bit words holding the type's bytes. */
#define AGES_RIGVM_TYPE_EXEC       0 /* wires only, no value */
#define AGES_RIGVM_TYPE_BOOL       1 /* uint32 0 or 1 */
#define AGES_RIGVM_TYPE_INT        2 /* int32 */
#define AGES_RIGVM_TYPE_FLOAT      3
#define AGES_RIGVM_TYPE_VEC2       4 /* 2 floats */
#define AGES_RIGVM_TYPE_VEC3       5 /* ages_vec3 */
#define AGES_RIGVM_TYPE_QUAT       6 /* ages_quat */
#define AGES_RIGVM_TYPE_TRANSFORM  7 /* ages_transform */
#define AGES_RIGVM_TYPE_NAME       8 /* uint32 ages_name_id */
#define AGES_RIGVM_TYPE_ITEM       9 /* ages_rigvm_item_ref */
#define AGES_RIGVM_TYPE_COUNT     10

#define AGES_RIGVM_ELEMENT_BONE    1
#define AGES_RIGVM_ELEMENT_NULL    2
#define AGES_RIGVM_ELEMENT_CONTROL 3
#define AGES_RIGVM_ELEMENT_CURVE   4

#define AGES_RIGVM_CONTROL_BOOL      1
#define AGES_RIGVM_CONTROL_FLOAT     2
#define AGES_RIGVM_CONTROL_INT       3
#define AGES_RIGVM_CONTROL_VEC2      4
#define AGES_RIGVM_CONTROL_POSITION  5
#define AGES_RIGVM_CONTROL_SCALE     6
#define AGES_RIGVM_CONTROL_ROTATION  7
#define AGES_RIGVM_CONTROL_TRANSFORM 8

typedef struct ages_rigvm_item_ref {
    uint32_t kind;     /* AGES_RIGVM_ELEMENT_* */
    uint32_t name_id;
} ages_rigvm_item_ref;
AGES_ASSERT_SIZE(ages_rigvm_item_ref, 8);

/* ---- node library ----------------------------------------------------------- *
 * type_id = ages_name_id(name), e.g. ages_name_id("math.float.add"). Names are
 * stable: a released node keeps its name and pin order; new pins go at the end. */
#define AGES_RIGVM_NODE_MUTABLE      1u /* has exec in and out */
#define AGES_RIGVM_NODE_STATEFUL     2u /* keeps state between evaluations */
#define AGES_RIGVM_NODE_CONTROL_FLOW 4u /* has exec blocks */
#define AGES_RIGVM_NODE_LOOP         8u
#define AGES_RIGVM_NODE_EVENT       16u /* graph entry point */
#define AGES_RIGVM_NODE_GENERIC     32u /* pins of type -1 take ages_rigvm_node_desc.value_type */
#define AGES_RIGVM_NODE_QUERY       64u /* world trace request */

#define AGES_RIGVM_TYPE_GENERIC     (-1)

#define AGES_RIGVM_PIN_INPUT   1
#define AGES_RIGVM_PIN_OUTPUT  2
#define AGES_RIGVM_PIN_IO      3

#define AGES_RIGVM_PIN_LITERAL_ONLY 1u
#define AGES_RIGVM_PIN_EXEC_BLOCK   2u /* a branch of a control-flow node */
#define AGES_RIGVM_PIN_ADVANCED     4u /* hidden until expanded */

typedef struct ages_rigvm_node_type_info {
    uint32_t size; uint32_t version;   /* AGES_RIGVM_NODE_TYPE_INFO_VERSION */
    uint32_t type_id; uint32_t flags;  /* AGES_RIGVM_NODE_* */
    uint32_t pin_count; uint32_t _pad0;
    char name[64];                     /* dotted, unique */
    char category[32];                 /* menu path, e.g. "Math/Float" */
} ages_rigvm_node_type_info;
#define AGES_RIGVM_NODE_TYPE_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_rigvm_node_type_info, 120);

typedef struct ages_rigvm_pin_info {
    char name[48];
    int32_t type;                      /* AGES_RIGVM_TYPE_* or _GENERIC */
    int32_t direction;                 /* AGES_RIGVM_PIN_INPUT.. */
    uint32_t flags;                    /* AGES_RIGVM_PIN_LITERAL_ONLY.. */
    uint32_t _pad0;
    uint32_t default_value[12];
} ages_rigvm_pin_info;
AGES_ASSERT_SIZE(ages_rigvm_pin_info, 112);

/* ---- hierarchy cook input --------------------------------------------------- *
 * Elements are topologically ordered: parent < index, -1 = root. A bone's parent
 * is a bone or -1. Curves have no parent. Names are unique within a kind. */
#define AGES_RIGVM_LIMIT_MIN_X 1u
#define AGES_RIGVM_LIMIT_MIN_Y 2u
#define AGES_RIGVM_LIMIT_MIN_Z 4u
#define AGES_RIGVM_LIMIT_MAX_X 8u
#define AGES_RIGVM_LIMIT_MAX_Y 16u
#define AGES_RIGVM_LIMIT_MAX_Z 32u

typedef struct ages_rigvm_element_desc {
    const char* name;               /* UTF-8, non-empty */
    int32_t kind;                   /* AGES_RIGVM_ELEMENT_* */
    int32_t parent;
    int32_t control_type;           /* AGES_RIGVM_CONTROL_*, 0 for other kinds */
    uint32_t flags;                 /* reserved, 0 */
    ages_transform initial_local;   /* controls: the offset from the parent */
    /* Controls and curves: the initial value. float, bool, int in pos.x (int
     * exact below 2^24); vec2 in pos.x,y; position in pos; scale in scale;
     * rotation in rot; transform in all three. Ignored for bones and nulls. */
    ages_transform initial_value;
    float limit_min[3];             /* value components; rotation: radians about
                                     * the host's right, up, forward */
    float limit_max[3];
    uint32_t limit_mask;            /* AGES_RIGVM_LIMIT_* */
    uint32_t _pad0;
} ages_rigvm_element_desc;
AGES_ASSERT_SIZE(ages_rigvm_element_desc, 152);

typedef struct ages_rigvm_hierarchy_desc {
    uint32_t size; uint32_t version;  /* AGES_RIGVM_HIERARCHY_DESC_VERSION */
    uint32_t element_count;           /* 1..AGES_RIGVM_MAX_ELEMENTS */
    uint32_t flags;                   /* reserved, 0 */
    const ages_rigvm_element_desc* elements;
} ages_rigvm_hierarchy_desc;
#define AGES_RIGVM_HIERARCHY_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_rigvm_hierarchy_desc, 24);

typedef struct ages_rigvm_element_info {
    uint32_t name_id; int32_t kind;
    int32_t parent; int32_t control_type;
    int32_t bone_index;               /* pose slot for bones, else -1 */
    int32_t curve_index;              /* curve slot for curves, else -1 */
} ages_rigvm_element_info;
AGES_ASSERT_SIZE(ages_rigvm_element_info, 24);

/* ---- graph (compile input) -------------------------------------------------- */
typedef struct ages_rigvm_node_desc {
    uint32_t type_id;
    uint32_t node_id;       /* host's stable id, nonzero, unique; used by diagnostics and debug */
    int32_t value_type;     /* for AGES_RIGVM_NODE_GENERIC, else 0 */
    uint32_t arg;           /* variable index (var.get/set), event name id, or case count */
    uint32_t max_slices;    /* loops: 1..MAX_SLICE, 0 = DEFAULT_SLICE */
    uint32_t flags;         /* reserved, 0 */
} ages_rigvm_node_desc;
AGES_ASSERT_SIZE(ages_rigvm_node_desc, 24);

typedef struct ages_rigvm_link_desc {
    uint32_t from_node; uint32_t from_pin;  /* indices into nodes[] and the node type's pins */
    uint32_t to_node;   uint32_t to_pin;
} ages_rigvm_link_desc;
AGES_ASSERT_SIZE(ages_rigvm_link_desc, 16);

typedef struct ages_rigvm_default_desc {
    uint32_t node; uint32_t pin;
    int32_t type; uint32_t _pad0;
    uint32_t value[12];
} ages_rigvm_default_desc;
AGES_ASSERT_SIZE(ages_rigvm_default_desc, 64);

#define AGES_RIGVM_VARIABLE_PUBLIC 1u /* shown on the component and settable by the host */

typedef struct ages_rigvm_variable_desc {
    const char* name;
    int32_t type;
    uint32_t flags;          /* AGES_RIGVM_VARIABLE_* */
    uint32_t value[12];      /* initial value */
} ages_rigvm_variable_desc;
AGES_ASSERT_SIZE(ages_rigvm_variable_desc, 64);

typedef struct ages_rigvm_variable_info {
    uint32_t name_id; int32_t type;
    uint32_t flags; uint32_t _pad0;
    char name[48];
} ages_rigvm_variable_info;
AGES_ASSERT_SIZE(ages_rigvm_variable_info, 64);

typedef struct ages_rigvm_graph_desc {
    uint32_t size; uint32_t version;  /* AGES_RIGVM_GRAPH_DESC_VERSION */
    uint32_t node_count; uint32_t link_count;
    uint32_t default_count; uint32_t variable_count;
    const ages_rigvm_node_desc* nodes;
    const ages_rigvm_link_desc* links;
    const ages_rigvm_default_desc* defaults;
    const ages_rigvm_variable_desc* variables;
} ages_rigvm_graph_desc;
#define AGES_RIGVM_GRAPH_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_rigvm_graph_desc, 56);

#define AGES_RIGVM_SEVERITY_WARNING 1
#define AGES_RIGVM_SEVERITY_ERROR   2

#define AGES_RIGVM_DIAG_UNKNOWN_NODE      1
#define AGES_RIGVM_DIAG_BAD_LINK          2
#define AGES_RIGVM_DIAG_TYPE_MISMATCH     3
#define AGES_RIGVM_DIAG_CYCLE             4
#define AGES_RIGVM_DIAG_DUPLICATE_INPUT   5
#define AGES_RIGVM_DIAG_NO_ENTRY          6
#define AGES_RIGVM_DIAG_UNREACHABLE       7  /* warning */
#define AGES_RIGVM_DIAG_BAD_LITERAL       8
#define AGES_RIGVM_DIAG_TOO_LARGE         9

typedef struct ages_rigvm_diagnostic {
    int32_t severity; int32_t code;
    uint32_t node_id;   /* 0 = the graph */
    int32_t pin;        /* -1 = the node */
    char message[112];
} ages_rigvm_diagnostic;
AGES_ASSERT_SIZE(ages_rigvm_diagnostic, 128);

/* ---- assets and instances --------------------------------------------------- */
typedef struct ages_rigvm_program_info {
    uint32_t size; uint32_t version;   /* AGES_RIGVM_PROGRAM_INFO_VERSION */
    uint32_t node_count; uint32_t instruction_count;
    uint32_t variable_count; uint32_t query_count;
    uint32_t work_bytes; uint32_t state_bytes;
    uint64_t content_hash;
} ages_rigvm_program_info;
#define AGES_RIGVM_PROGRAM_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_rigvm_program_info, 40);

AGES_DEFINE_HANDLE(ages_rigvm_instance);

typedef struct ages_rigvm_instance_desc {
    uint32_t size; uint32_t version;   /* AGES_RIGVM_INSTANCE_DESC_VERSION */
    ages_asset_id program;
    ages_asset_id hierarchy;
    uint64_t user_data;
    uint32_t seed;                     /* random and noise nodes */
    uint32_t max_instructions;         /* 0 = AGES_RIGVM_DEFAULT_INSTRUCTIONS */
} ages_rigvm_instance_desc;
#define AGES_RIGVM_INSTANCE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_rigvm_instance_desc, 40);

/* A variable or control value. set: all fields in. get: inst and name_id in,
 * type and value out; type = 0 when the name does not exist. */
typedef struct ages_rigvm_value {
    ages_rigvm_instance inst;
    uint32_t name_id;
    int32_t type;
    uint32_t value[12];
} ages_rigvm_value;
AGES_ASSERT_SIZE(ages_rigvm_value, 64);

/* ---- frame ------------------------------------------------------------------ */
typedef struct ages_rigvm_trace_request {
    uint32_t query_id;    /* echo it in the hit */
    uint32_t mask;        /* host-defined layer mask */
    ages_vec3 start;      /* world space */
    ages_vec3 end;
    float radius;         /* 0 = ray */
    float _pad0;
} ages_rigvm_trace_request;
AGES_ASSERT_SIZE(ages_rigvm_trace_request, 40);

typedef struct ages_rigvm_trace_hit {
    uint32_t query_id;
    uint32_t hit;         /* 0 = no hit */
    ages_vec3 position;   /* world space */
    float distance;
    ages_vec3 normal;
    float _pad0;
} ages_rigvm_trace_hit;
AGES_ASSERT_SIZE(ages_rigvm_trace_hit, 40);

#define AGES_RIGVM_WARN_MISSING_ELEMENT 1u /* a node names an element the hierarchy lacks */
#define AGES_RIGVM_WARN_SLICE_CLAMPED   2u /* a loop ran past its max_slices */
#define AGES_RIGVM_WARN_REQUESTS_FULL   4u

typedef struct ages_rigvm_item {
    ages_rigvm_instance inst;
    const ages_transform* in_local;     /* [bone_count] LOCAL pose, bone_index order */
    ages_transform* out_local;          /* [bone_count]; may equal in_local */
    const float* in_curves;             /* [curve_count] or null */
    float* out_curves;                  /* [curve_count] or null */
    const ages_rigvm_trace_hit* hits;   /* [hit_count] answers to last frame's requests */
    ages_rigvm_trace_request* requests; /* [request_capacity] or null */
    ages_transform root_to_world;       /* character model space to world */
    double time;                        /* absolute seconds */
    float delta_time;
    uint32_t bone_count;
    uint32_t curve_count;
    uint32_t flags;                     /* reserved, 0 */
    uint32_t hit_count;
    uint32_t request_capacity;
    int32_t result;                     /* out: AGES_OK or an error; on error out = in */
    uint32_t warnings;                  /* out: AGES_RIGVM_WARN_* */
    uint32_t request_count;             /* out */
    uint32_t _pad0;
} ages_rigvm_item;
AGES_ASSERT_SIZE(ages_rigvm_item, 152);

typedef struct ages_rigvm_frame {
    uint32_t size; uint32_t version;    /* AGES_RIGVM_FRAME_VERSION */
    uint32_t item_count; uint32_t _pad0;
    ages_rigvm_item* items;
} ages_rigvm_frame;
#define AGES_RIGVM_FRAME_VERSION 1u
AGES_ASSERT_SIZE(ages_rigvm_frame, 24);

/* ---- debug ------------------------------------------------------------------ */
#define AGES_RIGVM_DEBUG_TRACE 1u /* record node visits and keep work memory readable */

#define AGES_RIGVM_SPACE_LOCAL 0
#define AGES_RIGVM_SPACE_MODEL 1

typedef struct ages_rigvm_debug_node {
    uint32_t node_id;
    uint32_t visits;       /* in the last evaluation */
    uint32_t first_order;  /* 1-based order of first visit, 0 = not run */
    uint32_t _pad0;
} ages_rigvm_debug_node;
AGES_ASSERT_SIZE(ages_rigvm_debug_node, 16);

/* ---- function table ---------------------------------------------------------- */
typedef struct ages_rigvm_api {
    uint32_t size; uint32_t version;     /* version = AGES_RIGVM_API_MINOR */

    /* -- assets (register/unregister MAIN, info READ) --
     * First, as in every system with assets: the host helper that registers and
     * re-registers them on hot-swap relies on it. */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, ages_asset_id id,
                                            const void* blob, uint64_t blob_size, uint32_t flags);
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, ages_asset_id id);
    ages_result (AGES_CALL *asset_info)(ages_plugin_ctx* ctx, ages_asset_id id, ages_asset_info* out);

    /* -- node library (READ) -- */
    ages_result (AGES_CALL *node_type_count)(ages_plugin_ctx* ctx, uint32_t* out_count);
    ages_result (AGES_CALL *node_type_info)(ages_plugin_ctx* ctx, uint32_t index,
                                            ages_rigvm_node_type_info* out);
    ages_result (AGES_CALL *node_type_pin)(ages_plugin_ctx* ctx, uint32_t type_id, uint32_t pin,
                                           ages_rigvm_pin_info* out);

    /* -- cook (MAIN) -- */
    ages_result (AGES_CALL *hierarchy_cook)(ages_plugin_ctx* ctx, const ages_rigvm_hierarchy_desc* desc,
                                            const ages_writer* out);
    /* Writes up to `capacity` diagnostics and the total in out_count. On any
     * error returns AGES_ERR_RIGVM_COMPILE and writes no blob. */
    ages_result (AGES_CALL *compile)(ages_plugin_ctx* ctx, const ages_rigvm_graph_desc* desc,
                                     ages_rigvm_diagnostic* diagnostics, uint32_t capacity,
                                     uint32_t* out_count, const ages_writer* out);

    /* -- assets, continued (READ) -- */
    ages_result (AGES_CALL *program_info)(ages_plugin_ctx* ctx, ages_asset_id program,
                                          ages_rigvm_program_info* out);
    ages_result (AGES_CALL *program_variables)(ages_plugin_ctx* ctx, ages_asset_id program,
                                               ages_rigvm_variable_info* out, uint32_t capacity,
                                               uint32_t* out_count);
    ages_result (AGES_CALL *hierarchy_elements)(ages_plugin_ctx* ctx, ages_asset_id hierarchy,
                                                ages_rigvm_element_info* out, uint32_t capacity,
                                                uint32_t* out_count);

    /* -- instances (MAIN) -- */
    ages_result (AGES_CALL *instance_create)(ages_plugin_ctx* ctx, const ages_rigvm_instance_desc* desc,
                                             ages_rigvm_instance* out);
    ages_result (AGES_CALL *instance_destroy)(ages_plugin_ctx* ctx, ages_rigvm_instance inst);
    ages_result (AGES_CALL *instance_reset)(ages_plugin_ctx* ctx, ages_rigvm_instance inst);
    ages_result (AGES_CALL *set_variables)(ages_plugin_ctx* ctx, const ages_rigvm_value* values,
                                           uint32_t count);
    ages_result (AGES_CALL *get_variables)(ages_plugin_ctx* ctx, ages_rigvm_value* values, uint32_t count);
    ages_result (AGES_CALL *set_controls)(ages_plugin_ctx* ctx, const ages_rigvm_value* values,
                                          uint32_t count);
    ages_result (AGES_CALL *get_controls)(ages_plugin_ctx* ctx, ages_rigvm_value* values, uint32_t count);
    ages_result (AGES_CALL *set_debug)(ages_plugin_ctx* ctx, ages_rigvm_instance inst, uint32_t flags);

    /* -- frame -- */
    /* MAIN. Validates every item; refuses a frame that lists an instance twice. */
    ages_result (AGES_CALL *frame_begin)(ages_plugin_ctx* ctx, ages_rigvm_frame* frame);
    void (AGES_CALL *evaluate_range)(ages_plugin_ctx* ctx, const ages_rigvm_frame* frame,
                                     uint32_t begin, uint32_t end, uint32_t worker_index); /* RANGE */
    ages_result (AGES_CALL *frame_end)(ages_plugin_ctx* ctx, ages_rigvm_frame* frame);      /* MAIN */

    /* -- read-back (READ) -- */
    ages_result (AGES_CALL *get_transforms)(ages_plugin_ctx* ctx, ages_rigvm_instance inst, int32_t space,
                                            const ages_rigvm_item_ref* elements, uint32_t count,
                                            ages_transform* out);
    ages_result (AGES_CALL *debug_nodes)(ages_plugin_ctx* ctx, ages_rigvm_instance inst,
                                         ages_rigvm_debug_node* out, uint32_t capacity,
                                         uint32_t* out_count);
    ages_result (AGES_CALL *debug_pin)(ages_plugin_ctx* ctx, ages_rigvm_instance inst, uint32_t node_id,
                                       uint32_t pin, int32_t* out_type, uint32_t* out_value);
} ages_rigvm_api;

AGES_END_C

#endif /* AGES_RIGVM_H */
