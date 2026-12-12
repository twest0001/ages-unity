/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_deform.h - mesh deformer graphs: a graph of compute kernels is cooked
 * into HLSL and a program blob, meshes are preprocessed into GPU lookup
 * streams, and each frame the library plans the dispatches. Public C API of the
 * "deform" system library. Design: docs/systems/deform/DESIGN.md.
 *
 * Engine-neutral. The library never touches the GPU: the engine compiles the
 * HLSL, owns every buffer and runs the dispatch list. No axis or handedness
 * convention is read; all geometry stays in the host's mesh space.
 *
 * Matrices: only ages_deform_affine (bind poses and bones), 3 rows by 4
 * columns, row-major storage, column vectors: p' = M * (p, 1).
 *
 * Threading (docs/ARCHITECTURE.md section 4):
 *   MAIN  never concurrent with any other call into this system;
 *   READ  concurrent with other READ and RANGE calls;
 *   RANGE job-safe over a disjoint index range.
 *
 * Every table function takes the plugin context first and returns ages_result.
 */
#ifndef AGES_DEFORM_H
#define AGES_DEFORM_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_DEFORM_API_MAJOR 1u
#define AGES_DEFORM_API_MINOR 0u
#define AGES_DEFORM_STATE_SCHEMA 1u
#define AGES_DEFORM_PROGRAM_FORMAT 1u

/* Limits (also answered by desc->query as "max_vertices", ...). */
#define AGES_DEFORM_MAX_VERTICES 4194304u
#define AGES_DEFORM_MAX_BONES 1024u
#define AGES_DEFORM_MAX_INFLUENCES 8u
#define AGES_DEFORM_MAX_MORPHS 256u
#define AGES_DEFORM_MAX_NODES 512u
#define AGES_DEFORM_MAX_PINS 4096u
#define AGES_DEFORM_MAX_LINKS 8192u
#define AGES_DEFORM_MAX_LOOP_COUNT 32u
#define AGES_DEFORM_MAX_BINDINGS 64u          /* per kernel */
#define AGES_DEFORM_MAX_CONSTANT_BYTES 65536u /* per kernel */
#define AGES_DEFORM_MAX_SOURCE_BYTES 262144u  /* generated HLSL per kernel */
#define AGES_DEFORM_MAX_INSTANCES 4096u
#define AGES_DEFORM_MAX_VARIABLES 128u
#define AGES_DEFORM_MAX_CONNECTED 12u         /* CONNECTIVITY neighbours per vertex */
#define AGES_DEFORM_CONSTANT_ALIGN 256u

/* System error codes. */
#define AGES_DEFORM_ERR_GRAPH -100       /* cook found errors: read the diagnostics */
#define AGES_DEFORM_ERR_MESH_MISMATCH -101 /* the program needs data the mesh lacks */
#define AGES_DEFORM_ERR_NO_LAYOUT -102   /* instance has no output vertex layout */

AGES_DEFINE_HANDLE(ages_deform_cooked);
AGES_DEFINE_HANDLE(ages_deform_instance);

/* HLSL value types. */
#define AGES_DEFORM_TYPE_NONE 0
#define AGES_DEFORM_TYPE_BOOL 1 /* uint in HLSL */
#define AGES_DEFORM_TYPE_FLOAT 2
#define AGES_DEFORM_TYPE_FLOAT2 3
#define AGES_DEFORM_TYPE_FLOAT3 4
#define AGES_DEFORM_TYPE_FLOAT4 5
#define AGES_DEFORM_TYPE_INT 6
#define AGES_DEFORM_TYPE_INT2 7
#define AGES_DEFORM_TYPE_INT3 8
#define AGES_DEFORM_TYPE_INT4 9
#define AGES_DEFORM_TYPE_UINT 10
#define AGES_DEFORM_TYPE_UINT2 11
#define AGES_DEFORM_TYPE_UINT3 12
#define AGES_DEFORM_TYPE_UINT4 13
#define AGES_DEFORM_TYPE_FLOAT3X4 14
#define AGES_DEFORM_TYPE_FLOAT4X4 15

/* ages_deform_graph.type */
#define AGES_DEFORM_GRAPH_SETUP 0     /* once per instance, and after reset */
#define AGES_DEFORM_GRAPH_UPDATE 1    /* every frame */
#define AGES_DEFORM_GRAPH_TRIGGERED 2 /* once after instance_trigger(name_id) */

/* ages_deform_node.kind */
#define AGES_DEFORM_NODE_KERNEL 1
#define AGES_DEFORM_NODE_INTERFACE 2   /* data interface; .di says which */
#define AGES_DEFORM_NODE_CONSTANT 3    /* params "value=..." */
#define AGES_DEFORM_NODE_VARIABLE 4    /* ref_index = variables[] */
#define AGES_DEFORM_NODE_RESOURCE 5    /* ref_index = resources[] */
#define AGES_DEFORM_NODE_LOOP_ENTRY 6  /* pair_node = its return node */
#define AGES_DEFORM_NODE_LOOP_RETURN 7 /* pair_node = its entry; loop_count */

/* ages_deform_node.di */
#define AGES_DEFORM_DI_NONE 0
#define AGES_DEFORM_DI_MESH 1
#define AGES_DEFORM_DI_SKIN 2
#define AGES_DEFORM_DI_MORPH 3
#define AGES_DEFORM_DI_MASK 4         /* params "mask=<name>"; bones come from instance_set_mask */
#define AGES_DEFORM_DI_DUPVERTS 5
#define AGES_DEFORM_DI_CONNECTIVITY 6
#define AGES_DEFORM_DI_HALFEDGE 7
#define AGES_DEFORM_DI_BUFFER 8       /* a resource read or written by a kernel */
#define AGES_DEFORM_DI_OUTPUT 9
#define AGES_DEFORM_DI_SCENE 10
#define AGES_DEFORM_DI_COMPONENT 11

/* ages_deform_pin.direction */
#define AGES_DEFORM_PIN_INPUT 0
#define AGES_DEFORM_PIN_OUTPUT 1

/* ages_deform_pin.flags: write mode of a resource input. */
#define AGES_DEFORM_PIN_ATOMIC_ADD 1u
#define AGES_DEFORM_PIN_ATOMIC_MIN 2u
#define AGES_DEFORM_PIN_ATOMIC_MAX 4u

/* ages_deform_resource.flags */
#define AGES_DEFORM_RESOURCE_PERSISTENT 1u /* keeps its contents between frames */

typedef struct ages_deform_affine {
    float m[12];
} ages_deform_affine;
AGES_ASSERT_SIZE(ages_deform_affine, 48);

/* ---- graph description (cook input) --------------------------------------
 * Flat arrays. Strings are (offset, length) into `text`, UTF-8, not
 * NUL-terminated. The host flattens function graphs and sub-graphs. */
typedef struct ages_deform_graph {
    uint32_t name_id; /* ages_name_id; the trigger name for TRIGGERED graphs */
    int32_t type;     /* AGES_DEFORM_GRAPH_* */
    uint32_t first_node;
    uint32_t node_count;
} ages_deform_graph;
AGES_ASSERT_SIZE(ages_deform_graph, 16);

typedef struct ages_deform_node {
    uint32_t id; /* host's stable id, echoed in diagnostics */
    int32_t kind;
    int32_t di;
    uint32_t flags; /* reserved, 0 */
    uint32_t first_pin;
    uint32_t pin_count;
    uint32_t name_offset;
    uint32_t name_length;
    uint32_t source_offset; /* KERNEL: HLSL source */
    uint32_t source_length;
    uint32_t params_offset; /* "key=value;key=value" */
    uint32_t params_length;
    uint32_t domain_offset; /* KERNEL: execution domain expression, e.g. "Vertex" */
    uint32_t domain_length;
    uint32_t group_size_x;  /* KERNEL: 1..1024, 0 = 64 */
    uint32_t ref_index;
    uint32_t loop_count;    /* LOOP_RETURN: 0..32 */
    uint32_t pair_node;     /* loop nodes: index in nodes[] of the other terminal */
} ages_deform_node;
AGES_ASSERT_SIZE(ages_deform_node, 72);

typedef struct ages_deform_pin {
    uint32_t id;
    int32_t direction;
    int32_t type;
    uint32_t flags;
    uint32_t name_offset; /* interface pins: the function name, e.g. "ReadPosition" */
    uint32_t name_length;
    uint32_t domain_offset; /* "" = singleton */
    uint32_t domain_length;
} ages_deform_pin;
AGES_ASSERT_SIZE(ages_deform_pin, 32);

typedef struct ages_deform_link {
    uint32_t from_pin; /* index in pins[]: an output */
    uint32_t to_pin;   /* index in pins[]: an input */
} ages_deform_link;
AGES_ASSERT_SIZE(ages_deform_link, 8);

typedef struct ages_deform_resource {
    uint32_t id;
    int32_t type;
    uint32_t flags;
    uint32_t name_offset;
    uint32_t name_length;
    uint32_t domain_offset;
    uint32_t domain_length;
    uint32_t _pad;
} ages_deform_resource;
AGES_ASSERT_SIZE(ages_deform_resource, 32);

typedef struct ages_deform_variable {
    uint32_t name_id;
    int32_t type;
    uint32_t name_offset;
    uint32_t name_length;
    float value[16]; /* default; int and uint types store their bit patterns */
} ages_deform_variable;
AGES_ASSERT_SIZE(ages_deform_variable, 80);

typedef struct ages_deform_graph_desc {
    uint32_t size; uint32_t version; /* AGES_DEFORM_GRAPH_DESC_VERSION */
    uint32_t graph_count;
    uint32_t node_count;
    uint32_t pin_count;
    uint32_t link_count;
    uint32_t resource_count;
    uint32_t variable_count;
    const ages_deform_graph* graphs;
    const ages_deform_node* nodes;
    const ages_deform_pin* pins;
    const ages_deform_link* links;
    const ages_deform_resource* resources;
    const ages_deform_variable* variables;
    const char* text;
    uint64_t text_size;
} ages_deform_graph_desc;
#define AGES_DEFORM_GRAPH_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_deform_graph_desc, 96);

/* ---- cook results --------------------------------------------------------- */
#define AGES_DEFORM_SEVERITY_WARNING 1
#define AGES_DEFORM_SEVERITY_ERROR 2

#define AGES_DEFORM_DIAG_CYCLE 1
#define AGES_DEFORM_DIAG_TYPE 2
#define AGES_DEFORM_DIAG_DOMAIN 3
#define AGES_DEFORM_DIAG_EXPRESSION 4
#define AGES_DEFORM_DIAG_NO_ENTRY 5   /* kernel source is unusable */
#define AGES_DEFORM_DIAG_NO_OUTPUT 6  /* nothing is written: nothing to run */
#define AGES_DEFORM_DIAG_LIMIT 7
#define AGES_DEFORM_DIAG_UNCONNECTED 8 /* warning: default value used */
#define AGES_DEFORM_DIAG_LOOP 9
#define AGES_DEFORM_DIAG_BAD_INPUT 10  /* bad index, string range or enum */

typedef struct ages_deform_diagnostic {
    int32_t severity;
    int32_t code;
    uint32_t node_id; /* 0 = whole graph */
    uint32_t pin_id;  /* 0 = whole node */
    uint32_t kernel_index;
    uint32_t line;    /* 1-based line in the kernel source, 0 = none */
    char message[104]; /* NUL-terminated */
} ages_deform_diagnostic;
AGES_ASSERT_SIZE(ages_deform_diagnostic, 128);

typedef struct ages_deform_cooked_info {
    uint32_t size; uint32_t version;
    uint32_t error_count;
    uint32_t warning_count;
    uint32_t kernel_count;
    uint32_t dispatch_count;
    uint32_t buffer_count;
    uint32_t variable_count;
    uint64_t blob_size;
} ages_deform_cooked_info;
AGES_ASSERT_SIZE(ages_deform_cooked_info, 40);

/* ---- programs ------------------------------------------------------------- */
typedef struct ages_deform_program_info {
    uint32_t size; uint32_t version;
    uint32_t kernel_count;
    uint32_t dispatch_count;
    uint32_t buffer_count;
    uint32_t variable_count;
    uint32_t constant_bytes; /* all dispatches of one frame, aligned */
    uint32_t di_mask;        /* bit n = AGES_DEFORM_DI_n is used */
} ages_deform_program_info;
AGES_ASSERT_SIZE(ages_deform_program_info, 32);

typedef struct ages_deform_kernel_info {
    uint32_t group_size[3];
    uint32_t binding_count;
    uint32_t constant_size;
    uint32_t source_length;
    char entry[48]; /* NUL-terminated */
    const char* source; /* generated HLSL; valid until program_unregister */
} ages_deform_kernel_info;
AGES_ASSERT_SIZE(ages_deform_kernel_info, 80);

/* ages_deform_binding_info.source and ages_deform_binding.source */
#define AGES_DEFORM_BIND_MESH_STREAM 1     /* id = AGES_DEFORM_STREAM_* */
#define AGES_DEFORM_BIND_INSTANCE_BUFFER 2 /* id = buffer index */
#define AGES_DEFORM_BIND_BONES 3           /* the instance's ages_deform_affine array */
#define AGES_DEFORM_BIND_OUTPUT_VERTICES 4 /* the engine's vertex buffer, byte address */

typedef struct ages_deform_binding_info {
    char name[64]; /* HLSL resource name, NUL-terminated */
    int32_t source;
    int32_t stream;
    uint32_t stride;
    uint32_t flags; /* 1 = read-write */
} ages_deform_binding_info;
AGES_ASSERT_SIZE(ages_deform_binding_info, 80);

typedef struct ages_deform_variable_info {
    uint32_t name_id;
    int32_t type;
    char name[48];
} ages_deform_variable_info;
AGES_ASSERT_SIZE(ages_deform_variable_info, 56);

/* ---- meshes --------------------------------------------------------------- */
typedef struct ages_deform_morph {
    uint32_t name_id;
    uint32_t delta_count;
    const uint32_t* vertex_indices;
    const ages_vec3* position_deltas;
    const ages_vec3* normal_deltas; /* may be null */
} ages_deform_morph;
AGES_ASSERT_SIZE(ages_deform_morph, 32);

typedef struct ages_deform_mesh_desc {
    uint32_t size; uint32_t version; /* AGES_DEFORM_MESH_DESC_VERSION */
    uint32_t vertex_count;
    uint32_t index_count; /* 3 per triangle */
    uint32_t uv_channel_count; /* 0..4 */
    uint32_t bone_count;
    uint32_t influences_per_vertex; /* 0 or 1..8 */
    uint32_t morph_count;
    const ages_vec3* positions;
    const ages_vec3* normals;
    const float* tangents; /* 4 per vertex, may be null */
    const float* uvs;      /* 2 * uv_channel_count per vertex, may be null */
    const uint32_t* colors; /* RGBA8, may be null */
    const uint32_t* indices;
    const uint16_t* bone_indices; /* influences_per_vertex per vertex */
    const float* bone_weights;
    const ages_deform_morph* morphs;
} ages_deform_mesh_desc;
#define AGES_DEFORM_MESH_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_deform_mesh_desc, 104);

/* GPU streams built from a mesh. */
#define AGES_DEFORM_STREAM_POSITIONS 1  /* float x3 */
#define AGES_DEFORM_STREAM_TANGENTS 2   /* float4 tangent x, float4 normal (w = sign) */
#define AGES_DEFORM_STREAM_UVS 3        /* float2 */
#define AGES_DEFORM_STREAM_COLORS 4     /* uint RGBA8 */
#define AGES_DEFORM_STREAM_INDICES 5    /* uint */
#define AGES_DEFORM_STREAM_INFLUENCES 6 /* per vertex, influences x {uint bone, float weight} */
#define AGES_DEFORM_STREAM_DUP_RANGES 7 /* uint2 {length, start} */
#define AGES_DEFORM_STREAM_DUPS 8       /* uint */
#define AGES_DEFORM_STREAM_NEIGHBOURS 9 /* uint x 12 per vertex, 0xFFFFFFFF = none */
#define AGES_DEFORM_STREAM_VERTEX_EDGE 10 /* int per vertex */
#define AGES_DEFORM_STREAM_EDGE_TWIN 11   /* int per half edge, -1 = boundary */
#define AGES_DEFORM_STREAM_MORPH_RANGES 12 /* uint2 {start, count} per vertex */
#define AGES_DEFORM_STREAM_MORPH_DELTAS 13 /* {uint morph, float3 dpos, float3 dnormal} */

typedef struct ages_deform_stream {
    const void* data; /* valid until mesh_unregister */
    uint32_t stride;
    uint32_t count;
} ages_deform_stream;
AGES_ASSERT_SIZE(ages_deform_stream, 16);

/* ---- instances ------------------------------------------------------------ */
#define AGES_DEFORM_NO_ATTRIBUTE 0xFFFFFFFFu

typedef struct ages_deform_vertex_layout {
    uint32_t stride;          /* bytes, multiple of 4 */
    uint32_t position_offset; /* float3 */
    uint32_t normal_offset;   /* float3, or AGES_DEFORM_NO_ATTRIBUTE */
    uint32_t tangent_offset;  /* float4, or AGES_DEFORM_NO_ATTRIBUTE */
    uint32_t color_offset;    /* unorm8x4, or AGES_DEFORM_NO_ATTRIBUTE */
    uint32_t _pad;
} ages_deform_vertex_layout;
AGES_ASSERT_SIZE(ages_deform_vertex_layout, 24);

/* ages_deform_buffer_desc.flags */
#define AGES_DEFORM_BUFFER_PERSISTENT 1u
#define AGES_DEFORM_BUFFER_HOST_UPLOAD 2u /* fill from instance_get_buffer_data */
#define AGES_DEFORM_BUFFER_ZERO_INIT 4u
#define AGES_DEFORM_BUFFER_ATOMIC 8u

typedef struct ages_deform_buffer_desc {
    uint32_t index;
    uint32_t stride;
    uint32_t count;
    uint32_t flags;
    uint32_t name_id;
    uint32_t data_version; /* when it changes: re-upload (HOST_UPLOAD) or clear (ZERO_INIT) */
} ages_deform_buffer_desc;
AGES_ASSERT_SIZE(ages_deform_buffer_desc, 24);

/* ---- frame ---------------------------------------------------------------- */
typedef struct ages_deform_frame {
    uint32_t size; uint32_t version; /* AGES_DEFORM_FRAME_VERSION */
    float time;       /* seconds */
    float delta_time; /* seconds */
    uint32_t frame_number;
    uint32_t flags; /* reserved, 0 */
} ages_deform_frame;
#define AGES_DEFORM_FRAME_VERSION 1u
AGES_ASSERT_SIZE(ages_deform_frame, 24);

typedef struct ages_deform_dispatch {
    ages_deform_instance instance;
    uint32_t kernel_index;
    uint32_t flags; /* reserved, 0 */
    uint32_t groups[3];
    uint32_t first_binding;
    uint32_t binding_count;
    uint32_t constants_offset; /* aligned to AGES_DEFORM_CONSTANT_ALIGN */
    uint32_t constants_size;
    uint32_t _pad;
} ages_deform_dispatch;
AGES_ASSERT_SIZE(ages_deform_dispatch, 48);

typedef struct ages_deform_binding {
    uint32_t slot; /* index into the kernel's binding_info list */
    int32_t source;
    uint32_t id;
    uint32_t _pad;
} ages_deform_binding;
AGES_ASSERT_SIZE(ages_deform_binding, 16);

typedef struct ages_deform_plan_counts {
    uint32_t dispatch_count;
    uint32_t binding_count;
    uint32_t constant_bytes;
    uint32_t _pad;
} ages_deform_plan_counts;
AGES_ASSERT_SIZE(ages_deform_plan_counts, 16);

/* ---- RANGE jobs ----------------------------------------------------------- */
/* out[i] = root_inverse * bones[i] * inverse_bind[i], for i < count. */
typedef struct ages_deform_skin_job {
    const ages_deform_affine* bones;        /* bone to world */
    const ages_deform_affine* inverse_bind; /* mesh to bone */
    const ages_deform_affine* root_inverse; /* world to mesh; null = identity */
    ages_deform_affine* out_matrices;
    uint32_t count;
    uint32_t _pad;
} ages_deform_skin_job;
AGES_ASSERT_SIZE(ages_deform_skin_job, 40);

/* CPU linear blend skinning: the reference the GPU kernels are tested against. */
typedef struct ages_deform_reference_job {
    const ages_vec3* positions;
    const ages_vec3* normals; /* may be null */
    const uint16_t* bone_indices;
    const float* bone_weights;
    const ages_deform_affine* matrices;
    ages_vec3* out_positions;
    ages_vec3* out_normals; /* may be null */
    uint32_t vertex_count;
    uint32_t influences_per_vertex;
    uint32_t bone_count;
    uint32_t _pad;
} ages_deform_reference_job;
AGES_ASSERT_SIZE(ages_deform_reference_job, 72);

typedef struct ages_deform_stats {
    uint32_t size; uint32_t version;
    uint32_t instance_count;
    uint32_t program_count;
    uint32_t mesh_count;
    uint32_t last_dispatch_count;
    uint64_t bytes_allocated;
} ages_deform_stats;
AGES_ASSERT_SIZE(ages_deform_stats, 32);

/* ---- function table ------------------------------------------------------- */
typedef struct ages_deform_api {
    uint32_t size; uint32_t version; /* sizeof(ages_deform_api), AGES_DEFORM_API_MINOR */

    /* MAIN: compiles a graph. A handle is returned for AGES_OK and also for
     * AGES_DEFORM_ERR_GRAPH, so the diagnostics can be read; destroy both. */
    ages_result (AGES_CALL *cook)(ages_plugin_ctx* ctx, const ages_deform_graph_desc* desc, ages_deform_cooked* out_cooked);
    /* READ */
    ages_result (AGES_CALL *cooked_get_info)(ages_plugin_ctx* ctx, ages_deform_cooked cooked, ages_deform_cooked_info* out_info);
    /* READ: writes min(count, capacity); *out_count = total. */
    ages_result (AGES_CALL *cooked_get_diagnostics)(ages_plugin_ctx* ctx, ages_deform_cooked cooked,
                                                    ages_deform_diagnostic* out_diagnostics, uint32_t capacity, uint32_t* out_count);
    /* MAIN: writes the program blob. AGES_ERR_STATE if the cook had errors. */
    ages_result (AGES_CALL *cooked_serialize)(ages_plugin_ctx* ctx, ages_deform_cooked cooked, const ages_writer* out);
    /* MAIN */
    ages_result (AGES_CALL *cooked_destroy)(ages_plugin_ctx* ctx, ages_deform_cooked cooked);

    /* MAIN: the blob is copied. Replacing a live id keeps its instances if the
     * variables still match and sets them to run setup again. */
    ages_result (AGES_CALL *program_register)(ages_plugin_ctx* ctx, uint64_t program_id, const void* blob, uint64_t blob_size);
    /* MAIN: AGES_ERR_STATE while an instance uses it. */
    ages_result (AGES_CALL *program_unregister)(ages_plugin_ctx* ctx, uint64_t program_id);
    /* READ */
    ages_result (AGES_CALL *program_get_info)(ages_plugin_ctx* ctx, uint64_t program_id, ages_deform_program_info* out_info);
    /* READ */
    ages_result (AGES_CALL *program_get_kernel)(ages_plugin_ctx* ctx, uint64_t program_id, uint32_t kernel_index,
                                                ages_deform_kernel_info* out_info);
    /* READ: writes min(binding_count, capacity); *out_count = binding_count. */
    ages_result (AGES_CALL *program_get_bindings)(ages_plugin_ctx* ctx, uint64_t program_id, uint32_t kernel_index,
                                                  ages_deform_binding_info* out_bindings, uint32_t capacity, uint32_t* out_count);
    /* READ */
    ages_result (AGES_CALL *program_get_variables)(ages_plugin_ctx* ctx, uint64_t program_id,
                                                   ages_deform_variable_info* out_variables, uint32_t capacity, uint32_t* out_count);

    /* MAIN: copies the mesh and builds every stream it can. */
    ages_result (AGES_CALL *mesh_register)(ages_plugin_ctx* ctx, uint64_t mesh_id, const ages_deform_mesh_desc* desc);
    /* MAIN: AGES_ERR_STATE while an instance uses it. */
    ages_result (AGES_CALL *mesh_unregister)(ages_plugin_ctx* ctx, uint64_t mesh_id);
    /* READ: AGES_ERR_NOT_FOUND if the mesh has no data for the stream. */
    ages_result (AGES_CALL *mesh_get_stream)(ages_plugin_ctx* ctx, uint64_t mesh_id, int32_t stream, ages_deform_stream* out_stream);

    /* MAIN */
    ages_result (AGES_CALL *instance_create)(ages_plugin_ctx* ctx, uint64_t program_id, uint64_t mesh_id,
                                             ages_deform_instance* out_instance);
    /* MAIN */
    ages_result (AGES_CALL *instance_destroy)(ages_plugin_ctx* ctx, ages_deform_instance instance);
    /* MAIN: required before the instance appears in a plan. */
    ages_result (AGES_CALL *instance_set_output_layout)(ages_plugin_ctx* ctx, ages_deform_instance instance,
                                                        const ages_deform_vertex_layout* layout);
    /* MAIN: values holds 16 floats per name. Unknown names are skipped and the
     * call returns AGES_ERR_NOT_FOUND after applying the rest. */
    ages_result (AGES_CALL *instance_set_variables)(ages_plugin_ctx* ctx, ages_deform_instance instance,
                                                    const uint32_t* name_ids, const float* values, uint32_t count);
    /* MAIN: one weight per mesh morph, in mesh order. */
    ages_result (AGES_CALL *instance_set_morph_weights)(ages_plugin_ctx* ctx, ages_deform_instance instance,
                                                        const float* weights, uint32_t count);
    /* MAIN: the bones of one MASK interface, by name_id of its mask name. The
     * host resolves bone names and any expansion toward the root. The mask is
     * the summed weight of those bones per vertex; unset masks read 0. */
    ages_result (AGES_CALL *instance_set_mask)(ages_plugin_ctx* ctx, ages_deform_instance instance, uint32_t name_id,
                                               const uint16_t* bones, uint32_t count);
    /* MAIN: mesh to world, for the COMPONENT interface. */
    ages_result (AGES_CALL *instance_set_transform)(ages_plugin_ctx* ctx, ages_deform_instance instance,
                                                    const ages_deform_affine* mesh_to_world);
    /* MAIN: runs the triggered graph named name_id in the next plan, once. */
    ages_result (AGES_CALL *instance_trigger)(ages_plugin_ctx* ctx, ages_deform_instance instance, uint32_t name_id);
    /* MAIN: the next plan runs setup again and asks for zeroed persistent buffers. */
    ages_result (AGES_CALL *instance_reset)(ages_plugin_ctx* ctx, ages_deform_instance instance);
    /* READ: writes min(count, capacity); *out_count = buffer count. */
    ages_result (AGES_CALL *instance_get_buffers)(ages_plugin_ctx* ctx, ages_deform_instance instance,
                                                  ages_deform_buffer_desc* out_buffers, uint32_t capacity, uint32_t* out_count);
    /* READ: data of a HOST_UPLOAD buffer; valid until the next MAIN call. */
    ages_result (AGES_CALL *instance_get_buffer_data)(ages_plugin_ctx* ctx, ages_deform_instance instance,
                                                      uint32_t buffer_index, ages_deform_stream* out_data);

    /* RANGE */
    ages_result (AGES_CALL *skin_matrices_range)(ages_plugin_ctx* ctx, const ages_deform_skin_job* job, uint32_t begin, uint32_t end);
    /* RANGE */
    ages_result (AGES_CALL *skin_reference_range)(ages_plugin_ctx* ctx, const ages_deform_reference_job* job,
                                                  uint32_t begin, uint32_t end);

    /* MAIN: plans one frame for the listed instances, in order. If any output
     * is too small: AGES_ERR_BUFFER_TOO_SMALL, out_counts holds what is needed
     * and nothing changes (setup and trigger flags are not consumed). */
    ages_result (AGES_CALL *frame_plan)(ages_plugin_ctx* ctx, const ages_deform_frame* frame,
                                        const ages_deform_instance* instances, uint32_t instance_count,
                                        ages_deform_dispatch* out_dispatches, uint32_t dispatch_capacity,
                                        ages_deform_binding* out_bindings, uint32_t binding_capacity,
                                        uint8_t* out_constants, uint32_t constant_capacity,
                                        ages_deform_plan_counts* out_counts);
    /* READ */
    ages_result (AGES_CALL *stats_get)(ages_plugin_ctx* ctx, ages_deform_stats* out_stats);
} ages_deform_api;

AGES_END_C

#endif /* AGES_DEFORM_H */
