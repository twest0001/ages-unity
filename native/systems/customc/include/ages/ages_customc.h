/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_customc.h - the offline compiler of the "custom" system: the host builds
 * a node graph with source meshes and images, and compiles it to a model blob
 * that ages_custom.h loads. Editor and tool builds only. Public C API of the
 * "customc" system library. Design: docs/systems/custom/DESIGN.md.
 *
 * This header is our own code. The library behind it contains code derived from
 * Unreal Engine 5.9 under the Unreal Engine EULA.
 *
 * ---- Graph ------------------------------------------------------------------
 * Every node has one output. node_connect feeds a node's output into a named
 * input pin of another node; list pins take an index. Exactly one OBJECT node
 * is the root:
 *     OBJECT -CHILD[i]-> COMPONENT -CHILD[lod]-> LOD -CHILD[i]-> SURFACE
 *     SURFACE -MESH-> mesh node, -IMAGE[i]/COLOR[i]/SCALAR[i]-> value nodes
 * A pin's data type follows the source node. SWITCH and CONDITIONAL nodes work
 * on any one type; every input of one node must have the same type. Cycles and
 * type errors are reported by compile as diagnostics, never by crashing.
 *
 * ---- Threading --------------------------------------------------------------
 *   MAIN    everything except compile.
 *   OBJECT  compile: reads and writes its graph; different graphs may compile
 *           concurrently.
 * Compiling the same graph twice gives the same bytes.
 */
#ifndef AGES_CUSTOMC_H
#define AGES_CUSTOMC_H

#include "ages/ages_custom.h"

AGES_BEGIN_C

#define AGES_CUSTOMC_API_MAJOR 1u
#define AGES_CUSTOMC_API_MINOR 0u
#define AGES_CUSTOMC_STATE_SCHEMA 1u

#define AGES_CUSTOMC_MAX_NODES 1048576u

#define AGES_CUSTOMC_ERR_CANCELLED -100
#define AGES_CUSTOMC_ERR_COMPILE   -101 /* see the diagnostics */

AGES_DEFINE_HANDLE(ages_customc_graph);

/* ---- node kinds (values are stable; append only) ----------------------------- */
#define AGES_CUSTOMC_NODE_OBJECT 1
#define AGES_CUSTOMC_NODE_COMPONENT 2
#define AGES_CUSTOMC_NODE_LOD 3
#define AGES_CUSTOMC_NODE_SURFACE 4        /* PROP NAME, MATERIAL_REF */

#define AGES_CUSTOMC_NODE_PARAM_BOOL 10    /* PROP NAME, DEFAULT */
#define AGES_CUSTOMC_NODE_PARAM_ENUM 11    /* PROP NAME, DEFAULT, OPTION[i] */
#define AGES_CUSTOMC_NODE_PARAM_SCALAR 12  /* PROP NAME, DEFAULT, MIN, MAX */
#define AGES_CUSTOMC_NODE_PARAM_COLOR 13   /* PROP NAME, DEFAULT */
#define AGES_CUSTOMC_NODE_CONST_BOOL 14    /* PROP VALUE */
#define AGES_CUSTOMC_NODE_CONST_SCALAR 15  /* PROP VALUE */
#define AGES_CUSTOMC_NODE_CONST_COLOR 16   /* PROP VALUE */
#define AGES_CUSTOMC_NODE_SWITCH 17        /* SELECTOR (enum), OPTION_IN[i] */
#define AGES_CUSTOMC_NODE_CONDITIONAL 18   /* SELECTOR (bool), TRUE, FALSE */
#define AGES_CUSTOMC_NODE_SCALAR_ARITHMETIC 19 /* A, B; PROP OP (AGES_CUSTOMC_ARITH_*) */
#define AGES_CUSTOMC_NODE_COLOR_ARITHMETIC 20  /* A, B; PROP OP */
#define AGES_CUSTOMC_NODE_COLOR_FROM_SCALARS 21 /* CHANNEL[0..3] */
#define AGES_CUSTOMC_NODE_COLOR_SAMPLE_IMAGE 22 /* IMAGE, A (u), B (v) */

#define AGES_CUSTOMC_NODE_MESH_SOURCE 40       /* PROP SOURCE */
#define AGES_CUSTOMC_NODE_MESH_MERGE 41        /* CHILD[i] */
#define AGES_CUSTOMC_NODE_MESH_MORPH 42        /* BASE, FACTOR; PROP MORPH_NAME */
#define AGES_CUSTOMC_NODE_MESH_CLIP_WITH_MESH 43 /* BASE, CLIP */
#define AGES_CUSTOMC_NODE_MESH_REMOVE 44       /* BASE, CLIP (faces matching CLIP are removed) */

#define AGES_CUSTOMC_NODE_IMAGE_SOURCE 60      /* PROP SOURCE */
#define AGES_CUSTOMC_NODE_IMAGE_PLAIN_COLOR 61 /* COLOR; PROP WIDTH, HEIGHT, FORMAT */
#define AGES_CUSTOMC_NODE_IMAGE_LAYER 62       /* BASE, BLEND, MASK; PROP BLEND_MODE */
#define AGES_CUSTOMC_NODE_IMAGE_LAYER_COLOR 63 /* BASE, COLOR, MASK; PROP BLEND_MODE */
#define AGES_CUSTOMC_NODE_IMAGE_SWIZZLE 64     /* CHANNEL[i]; PROP CHANNEL_SOURCE[i], FORMAT */
#define AGES_CUSTOMC_NODE_IMAGE_RESIZE 65      /* BASE; PROP WIDTH, HEIGHT */
#define AGES_CUSTOMC_NODE_IMAGE_INVERT 66      /* BASE */
#define AGES_CUSTOMC_NODE_IMAGE_SATURATE 67    /* BASE, FACTOR */
#define AGES_CUSTOMC_NODE_IMAGE_LUMINANCE 68   /* BASE */
#define AGES_CUSTOMC_NODE_IMAGE_COLORMAP 69    /* BASE, MASK, BLEND (the palette) */
#define AGES_CUSTOMC_NODE_IMAGE_BINARISE 70    /* BASE, FACTOR (threshold) */
#define AGES_CUSTOMC_NODE_IMAGE_INTERPOLATE 71 /* FACTOR, OPTION_IN[i] */
#define AGES_CUSTOMC_NODE_IMAGE_FORMAT 72      /* BASE; PROP FORMAT */
#define AGES_CUSTOMC_NODE_IMAGE_CROP 73        /* BASE; PROP RECT */

/* ---- input pins ---------------------------------------------------------------- */
#define AGES_CUSTOMC_PIN_CHILD 1      /* list */
#define AGES_CUSTOMC_PIN_MESH 2
#define AGES_CUSTOMC_PIN_IMAGE 3      /* list on SURFACE */
#define AGES_CUSTOMC_PIN_COLOR 4      /* list on SURFACE */
#define AGES_CUSTOMC_PIN_SCALAR 5     /* list on SURFACE */
#define AGES_CUSTOMC_PIN_SELECTOR 6
#define AGES_CUSTOMC_PIN_OPTION_IN 7  /* list */
#define AGES_CUSTOMC_PIN_TRUE 8
#define AGES_CUSTOMC_PIN_FALSE 9
#define AGES_CUSTOMC_PIN_BASE 10
#define AGES_CUSTOMC_PIN_BLEND 11
#define AGES_CUSTOMC_PIN_MASK 12
#define AGES_CUSTOMC_PIN_FACTOR 13
#define AGES_CUSTOMC_PIN_A 14
#define AGES_CUSTOMC_PIN_B 15
#define AGES_CUSTOMC_PIN_CLIP 16
#define AGES_CUSTOMC_PIN_CHANNEL 17   /* list */

/* ---- properties ------------------------------------------------------------------ */
#define AGES_CUSTOMC_PROP_NAME 1           /* string; on SURFACE values: see PROP_VALUE_NAME */
#define AGES_CUSTOMC_PROP_OPTION 2         /* string, indexed */
#define AGES_CUSTOMC_PROP_VALUE_NAME 3     /* string, indexed by value slot: the material property */
#define AGES_CUSTOMC_PROP_MORPH_NAME 4     /* string */
#define AGES_CUSTOMC_PROP_DEFAULT 10       /* int (bool, enum) or float */
#define AGES_CUSTOMC_PROP_MIN 11           /* float */
#define AGES_CUSTOMC_PROP_MAX 12           /* float */
#define AGES_CUSTOMC_PROP_VALUE 13         /* int or float */
#define AGES_CUSTOMC_PROP_OP 14            /* int */
#define AGES_CUSTOMC_PROP_BLEND_MODE 15    /* int, AGES_CUSTOMC_BLEND_* */
#define AGES_CUSTOMC_PROP_WIDTH 16         /* int */
#define AGES_CUSTOMC_PROP_HEIGHT 17        /* int */
#define AGES_CUSTOMC_PROP_FORMAT 18        /* int, AGES_CUSTOM_FORMAT_* */
#define AGES_CUSTOMC_PROP_CHANNEL_SOURCE 19 /* int, indexed by output channel */
#define AGES_CUSTOMC_PROP_RECT 20          /* float[4]: x, y, width, height in pixels */
#define AGES_CUSTOMC_PROP_SOURCE 21        /* int: id from source_*_add */
#define AGES_CUSTOMC_PROP_MATERIAL_REF 22  /* int: host id, passed through to surfaces */
#define AGES_CUSTOMC_PROP_LAYOUT_GRID 23   /* float[2] on SURFACE: grid width and height in blocks */
#define AGES_CUSTOMC_PROP_LAYOUT_UV 24     /* int on SURFACE: the UV set that is packed */
#define AGES_CUSTOMC_PROP_LAYOUT_BLOCK 25  /* float[4], indexed on SURFACE: x, y, width, height in blocks */

#define AGES_CUSTOMC_ARITH_ADD 0
#define AGES_CUSTOMC_ARITH_SUBTRACT 1
#define AGES_CUSTOMC_ARITH_MULTIPLY 2
#define AGES_CUSTOMC_ARITH_DIVIDE 3

#define AGES_CUSTOMC_BLEND_BLEND 0
#define AGES_CUSTOMC_BLEND_MULTIPLY 1
#define AGES_CUSTOMC_BLEND_SOFT_LIGHT 2
#define AGES_CUSTOMC_BLEND_HARD_LIGHT 3
#define AGES_CUSTOMC_BLEND_BURN 4
#define AGES_CUSTOMC_BLEND_DODGE 5
#define AGES_CUSTOMC_BLEND_SCREEN 6
#define AGES_CUSTOMC_BLEND_OVERLAY 7
#define AGES_CUSTOMC_BLEND_LIGHTEN 8
#define AGES_CUSTOMC_BLEND_NORMAL_COMBINE 9

/* ---- sources ------------------------------------------------------------------- */
typedef struct ages_customc_mesh {
    uint32_t size; uint32_t version; /* AGES_CUSTOMC_MESH_VERSION */
    uint32_t influences;             /* 0, 4 or 8 */
    uint32_t uv_count;               /* <= AGES_CUSTOM_MAX_UVS */
    ages_cview positions;            /* ages_vec3 (required) */
    ages_cview normals;              /* ages_vec3 */
    ages_cview tangents;             /* float[4] */
    ages_cview colors;               /* float[4] */
    ages_cview uvs[AGES_CUSTOM_MAX_UVS]; /* float[2] */
    ages_cview bone_indices;         /* uint16 [vertices * influences] */
    ages_cview bone_weights;         /* float [vertices * influences] */
    ages_cview indices;              /* uint32, 3 per triangle (required) */
    ages_cview bones;                /* ages_custom_bone, parents first */
} ages_customc_mesh;
#define AGES_CUSTOMC_MESH_VERSION 1u
AGES_ASSERT_SIZE(ages_customc_mesh, 304);

typedef struct ages_customc_morph {
    uint32_t size; uint32_t version; /* AGES_CUSTOMC_MORPH_VERSION */
    uint32_t name_id;
    uint32_t _pad0;
    ages_cview position_deltas;      /* ages_vec3, one per vertex of the mesh source */
    ages_cview normal_deltas;        /* ages_vec3, optional */
} ages_customc_morph;
#define AGES_CUSTOMC_MORPH_VERSION 1u
AGES_ASSERT_SIZE(ages_customc_morph, 64);

/* ---- compile --------------------------------------------------------------------- */
#define AGES_CUSTOMC_COMPILE_PARALLEL 1u
#define AGES_CUSTOMC_COMPILE_NO_OPTIMIZE 2u

typedef struct ages_customc_compile_desc {
    uint32_t size; uint32_t version; /* AGES_CUSTOMC_COMPILE_DESC_VERSION */
    uint32_t flags;                  /* AGES_CUSTOMC_COMPILE_* */
    uint32_t max_image_size;         /* 0 = no limit */
} ages_customc_compile_desc;
#define AGES_CUSTOMC_COMPILE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_customc_compile_desc, 16);

#define AGES_CUSTOMC_INFO 0
#define AGES_CUSTOMC_WARNING 1
#define AGES_CUSTOMC_ERROR 2

typedef struct ages_customc_diagnostic {
    uint32_t size; uint32_t version; /* set by the caller: AGES_CUSTOMC_DIAGNOSTIC_VERSION */
    int32_t severity;                /* AGES_CUSTOMC_INFO/WARNING/ERROR */
    uint32_t node;                   /* 0 = the graph as a whole */
    char message[240];               /* UTF-8, NUL-terminated */
} ages_customc_diagnostic;
#define AGES_CUSTOMC_DIAGNOSTIC_VERSION 1u
AGES_ASSERT_SIZE(ages_customc_diagnostic, 256);

/* ---- function table -------------------------------------------------------------- */
typedef struct ages_customc_api {
    uint32_t size; uint32_t version; /* sizeof(ages_customc_api), AGES_CUSTOMC_API_MINOR */

    ages_result (AGES_CALL *graph_create)(ages_plugin_ctx* ctx, ages_customc_graph* out);
    ages_result (AGES_CALL *graph_destroy)(ages_plugin_ctx* ctx, ages_customc_graph graph);

    /* Node ids start at 1 and are dense per graph. */
    ages_result (AGES_CALL *node_add)(ages_plugin_ctx* ctx, ages_customc_graph graph, int32_t kind, uint32_t* out_node);
    ages_result (AGES_CALL *node_connect)(ages_plugin_ctx* ctx, ages_customc_graph graph, uint32_t from_node,
                                          uint32_t to_node, int32_t pin, uint32_t index);
    ages_result (AGES_CALL *node_set_int)(ages_plugin_ctx* ctx, ages_customc_graph graph, uint32_t node, int32_t prop,
                                          uint32_t index, int64_t value);
    ages_result (AGES_CALL *node_set_float)(ages_plugin_ctx* ctx, ages_customc_graph graph, uint32_t node, int32_t prop,
                                            uint32_t index, const float* values, uint32_t count);
    ages_result (AGES_CALL *node_set_string)(ages_plugin_ctx* ctx, ages_customc_graph graph, uint32_t node, int32_t prop,
                                             uint32_t index, const char* utf8);

    /* Sources are copied. Ids start at 1. */
    ages_result (AGES_CALL *source_mesh_add)(ages_plugin_ctx* ctx, ages_customc_graph graph,
                                             const ages_customc_mesh* mesh, uint32_t* out_source);
    ages_result (AGES_CALL *source_morph_add)(ages_plugin_ctx* ctx, ages_customc_graph graph, uint32_t mesh_source,
                                              const ages_customc_morph* morph);
    ages_result (AGES_CALL *source_image_add)(ages_plugin_ctx* ctx, ages_customc_graph graph,
                                              const ages_custom_image_desc* image, uint32_t* out_source);

    /* A named state; `params` are the parameter nodes expected to change often.
     * Without any, the model has one state named "default". */
    ages_result (AGES_CALL *state_add)(ages_plugin_ctx* ctx, ages_customc_graph graph, const char* utf8_name,
                                       const uint32_t* params, uint32_t count);

    /* OBJECT: AGES_ERR_COMPILE leaves no model; read the diagnostics either way. */
    ages_result (AGES_CALL *compile)(ages_plugin_ctx* ctx, ages_customc_graph graph,
                                     const ages_customc_compile_desc* desc, const int32_t* cancel);
    ages_result (AGES_CALL *model_size)(ages_plugin_ctx* ctx, ages_customc_graph graph, uint64_t* out_size);
    ages_result (AGES_CALL *model_copy)(ages_plugin_ctx* ctx, ages_customc_graph graph, const ages_buffer* out);
    ages_result (AGES_CALL *diagnostic_count)(ages_plugin_ctx* ctx, ages_customc_graph graph, uint32_t* out_count);
    ages_result (AGES_CALL *diagnostic_get)(ages_plugin_ctx* ctx, ages_customc_graph graph, uint32_t index,
                                            ages_customc_diagnostic* out);
} ages_customc_api;
AGES_ASSERT_SIZE(ages_customc_api, 8 + 16 * 8);

AGES_END_C

#endif /* AGES_CUSTOMC_H */
