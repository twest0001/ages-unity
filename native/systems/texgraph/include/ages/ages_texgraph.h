/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_texgraph.h - procedural texture graphs: validation, planning, caching and
 * resource scheduling for GPU image operations. Public C API of the "texgraph"
 * system library (docs/systems/texgraph/DESIGN.md).
 *
 * The library never touches a GPU. It turns a graph and parameter values into a
 * PLAN: resource operations (create / destroy a texture) and an ordered list of
 * PASSES. The host creates the textures, runs one compute kernel per pass (the
 * constant block is ages_tg_constants, byte for byte) and reports how many
 * passes it ran. Node types, their pins and pin order come from
 * ages_tg_catalog.def, shared with the kernels.
 *
 * Threading. MAIN: never concurrent with any other call into this system.
 * READ: concurrent with other READ calls. There are no RANGE entries.
 *
 * Every table function takes the plugin context first and returns ages_result.
 * List functions copy items [first, first + count); a range past the end is
 * AGES_ERR_INVALID_ARG and nothing is written.
 */
#ifndef AGES_TEXGRAPH_H
#define AGES_TEXGRAPH_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_TG_API_MAJOR 1u
#define AGES_TG_API_MINOR 0u
#define AGES_TG_STATE_SCHEMA 1u

/* ---- limits (also answered by desc->query) --------------------------------- */
#define AGES_TG_MAX_GRAPHS 1024u
#define AGES_TG_MAX_IMAGES 4096u
#define AGES_TG_MAX_INSTANCES 1024u
#define AGES_TG_MAX_NODES 4096u
#define AGES_TG_MAX_PARAMS 256u        /* exposed graph parameters */
#define AGES_TG_MAX_OUTPUTS 64u
#define AGES_TG_MAX_PREVIEWS 64u       /* preview nodes per plan */
#define AGES_TG_MAX_OP_INPUTS 8u
#define AGES_TG_MAX_OP_PARAMS 16u
#define AGES_TG_MAX_RAMP_STOPS 64u     /* gradient stops or curve keys */
#define AGES_TG_LUT_WIDTH 1024u        /* gradient and curve lookup textures (height 1) */
#define AGES_TG_MIN_SIZE_LOG2 2        /* 4 px */
#define AGES_TG_MAX_SIZE_LOG2 13       /* 8192 px */
#define AGES_TG_DEFAULT_TILE_LOG2 10u  /* 1024 px dispatch tiles */
#define AGES_TG_DEFAULT_BUDGET_BYTES (512ull << 20)

#define AGES_TG_NONE 0xFFFFFFFFu       /* "no index" / "no resource" */

/* ---- results (system range) ------------------------------------------------ */
#define AGES_TG_ERR_CYCLE         -100
#define AGES_TG_ERR_TYPE_MISMATCH -101
#define AGES_TG_ERR_UNKNOWN_OP    -102
#define AGES_TG_ERR_BUDGET        -103 /* the plan does not fit the pool budget */
#define AGES_TG_ERR_PLAN_OPEN     -104
#define AGES_TG_ERR_NO_PLAN       -105 /* no open plan with this serial */
#define AGES_TG_ERR_MISSING_IMAGE -106 /* an image node names an unregistered image */

AGES_DEFINE_HANDLE(ages_tg_instance);

/* ---- value types, formats, rules ------------------------------------------- */
#define AGES_TG_TYPE_NONE      0
#define AGES_TG_TYPE_IMAGE     1
#define AGES_TG_TYPE_FLOAT     2
#define AGES_TG_TYPE_FLOAT2    3
#define AGES_TG_TYPE_FLOAT3    4
#define AGES_TG_TYPE_FLOAT4    5
#define AGES_TG_TYPE_COLOR     6  /* linear RGBA */
#define AGES_TG_TYPE_INT       7
#define AGES_TG_TYPE_BOOL      8
#define AGES_TG_TYPE_ENUM      9
#define AGES_TG_TYPE_GRADIENT  10 /* literal data: ages_tg_gradient_stop[] */
#define AGES_TG_TYPE_CURVE     11 /* literal data: ages_tg_curve_key[] */
#define AGES_TG_TYPE_IMAGE_REF 12 /* uint64 id of a registered image */
#define AGES_TG_TYPE_HOST_REF  13 /* uint64 id the host understands (a material) */

#define AGES_TG_FORMAT_AUTO    0
#define AGES_TG_FORMAT_R8      1
#define AGES_TG_FORMAT_RG8     2
#define AGES_TG_FORMAT_RGBA8   3
#define AGES_TG_FORMAT_R16F    4
#define AGES_TG_FORMAT_RG16F   5
#define AGES_TG_FORMAT_RGBA16F 6
#define AGES_TG_FORMAT_R32F    7
#define AGES_TG_FORMAT_RGBA32F 8

/* Channel rule of an op's output when the node's format is AUTO. */
#define AGES_TG_CHANNELS_GRAY   1
#define AGES_TG_CHANNELS_COLOR  2
#define AGES_TG_CHANNELS_SAME   3 /* as the first connected image input, else GRAY */
#define AGES_TG_CHANNELS_WIDEST 4 /* widest connected image input, else GRAY */

#define AGES_TG_SIZE_GRAPH    0 /* the graph default (or the instance override) */
#define AGES_TG_SIZE_INPUT    1 /* first connected image input, log2 bias size_x/size_y */
#define AGES_TG_SIZE_ABSOLUTE 2 /* size_x/size_y are log2 width and height */

#define AGES_TG_PIN_INPUT  0 /* image, scalar-as-constant, gradient or curve */
#define AGES_TG_PIN_PARAM  1 /* a value packed into ages_tg_constants.param */
#define AGES_TG_PIN_OUTPUT 2

#define AGES_TG_PIN_VARIANT       1u /* enum that selects the kernel variant */
#define AGES_TG_PIN_ADVANCED      2u
#define AGES_TG_PIN_REQUIRES_IMAGE 4u /* no constant fallback in editors */

#define AGES_TG_OP_MULTIPASS 1u /* may emit several passes with transient textures */
#define AGES_TG_OP_SOURCE    2u /* needs no connected input */
#define AGES_TG_OP_HOST      4u /* run by the host, not by a kernel */

/* ---- graph blob ------------------------------------------------------------ *
 * Little-endian, no pointers. In order, each section starting on an 8-byte
 * boundary (zero padding), no other gaps:
 *   ages_tg_graph_header, node_def[], binding_def[], param_def[], output_def[],
 *   literal_def[], data (data_bytes), strings (string_bytes; NUL-terminated
 *   UTF-8; offset 0 is the empty string).
 * content_hash is FNV-1a 64 over bytes [header_size, total_size). The blob is
 * untrusted: every size, index, offset and enum is validated.
 *
 * Node i's bindings are [binding_begin, binding_begin + binding_count): one per
 * INPUT pin then PARAM pin in catalogue order. A node of an older op_version may
 * have fewer; the rest take pin defaults. Edges must form no cycle. Subgraphs
 * are flattened by the compiler. */
#define AGES_TG_GRAPH_MAGIC AGES_FOURCC('A', 'T', 'G', 'R')
#define AGES_TG_GRAPH_VERSION 1u

typedef struct ages_tg_graph_header {
    uint32_t magic;
    uint32_t version;
    uint32_t header_size;
    uint32_t total_size;
    uint64_t content_hash;
    uint32_t node_count;
    uint32_t binding_count;
    uint32_t param_count;
    uint32_t output_count;
    uint32_t literal_count;
    uint32_t data_bytes;
    uint32_t string_bytes;
    int32_t  default_format;      /* AGES_TG_FORMAT_*: sets the precision of AUTO nodes; AUTO =
                                     16-bit float. The op's channel rule picks 1 or 4 channels. */
    int32_t  default_log2_width;
    int32_t  default_log2_height;
    uint32_t flags;               /* 0 */
    uint32_t _pad0;
} ages_tg_graph_header;
AGES_ASSERT_SIZE(ages_tg_graph_header, 72);

typedef struct ages_tg_node_def {
    uint64_t uid;             /* stable editor id, nonzero, unique in the graph */
    uint32_t op_kind;         /* ages_name_id of the op name, e.g. "ages.tg.blend" */
    uint32_t op_version;
    uint32_t binding_begin;
    uint32_t binding_count;
    int32_t  size_mode;       /* AGES_TG_SIZE_* */
    int32_t  size_x;
    int32_t  size_y;
    int32_t  format;          /* AGES_TG_FORMAT_* */
    uint32_t name_str;
    uint32_t seed;            /* 0 = derived from uid */
    uint32_t flags;           /* 0 */
    uint32_t _pad0;
} ages_tg_node_def;
AGES_ASSERT_SIZE(ages_tg_node_def, 56);

#define AGES_TG_BIND_DEFAULT 0
#define AGES_TG_BIND_EDGE    1 /* a = source node index, b = output pin (0) */
#define AGES_TG_BIND_LITERAL 2 /* a = literal index */
#define AGES_TG_BIND_PARAM   3 /* a = graph parameter index */

typedef struct ages_tg_binding_def {
    int32_t  kind;
    uint32_t a;
    uint32_t b;
    uint32_t _pad0;
} ages_tg_binding_def;
AGES_ASSERT_SIZE(ages_tg_binding_def, 16);

typedef struct ages_tg_param_def {
    uint32_t name_id;
    uint32_t name_str;
    int32_t  type;            /* FLOAT..ENUM or IMAGE_REF */
    uint32_t enum_id;
    float    def_value[4];    /* INT/BOOL/ENUM: the value as float; IMAGE_REF: 0 */
    float    min_value;
    float    max_value;       /* min == max == 0: unbounded */
    uint32_t def_literal;     /* IMAGE_REF default: literal index, else AGES_TG_NONE */
    uint32_t flags;           /* 0 */
} ages_tg_param_def;
AGES_ASSERT_SIZE(ages_tg_param_def, 48);

#define AGES_TG_OUTPUT_SRGB       1u /* the host encodes sRGB when it bakes */
#define AGES_TG_OUTPUT_NORMAL_MAP 2u
#define AGES_TG_OUTPUT_NO_MIPS    4u

typedef struct ages_tg_output_def {
    uint32_t name_id;
    uint32_t name_str;
    uint32_t node;            /* source node index */
    uint32_t pin;             /* 0 */
    int32_t  log2_width;      /* 0 = the source node's size */
    int32_t  log2_height;
    int32_t  format;          /* AUTO = the source node's format */
    uint32_t flags;           /* AGES_TG_OUTPUT_* */
} ages_tg_output_def;
AGES_ASSERT_SIZE(ages_tg_output_def, 32);

typedef struct ages_tg_literal_def {
    int32_t  type;            /* AGES_TG_TYPE_* */
    uint32_t count;           /* stops or keys for GRADIENT/CURVE, else 1 */
    uint32_t data_offset;     /* into data: ramp elements, or the uint64 of a REF */
    uint32_t _pad0;
    float    value[4];        /* scalar and vector values */
} ages_tg_literal_def;
AGES_ASSERT_SIZE(ages_tg_literal_def, 32);

typedef struct ages_tg_gradient_stop { float position; float color[4]; } ages_tg_gradient_stop;
AGES_ASSERT_SIZE(ages_tg_gradient_stop, 20);
typedef struct ages_tg_curve_key { float x, y, in_tangent, out_tangent; } ages_tg_curve_key;
AGES_ASSERT_SIZE(ages_tg_curve_key, 16);

/* ---- diagnostics ----------------------------------------------------------- */
#define AGES_TG_SEVERITY_WARNING 1
#define AGES_TG_SEVERITY_ERROR   2

typedef struct ages_tg_diagnostic {
    uint64_t node_uid;        /* 0 = the whole graph */
    int32_t  code;            /* AGES_ERR_* or AGES_TG_ERR_* */
    int32_t  severity;        /* AGES_TG_SEVERITY_* */
    uint32_t pin;             /* input/param pin index, or AGES_TG_NONE */
    uint32_t _pad0;
    char     message[104];    /* UTF-8, NUL-terminated */
} ages_tg_diagnostic;
AGES_ASSERT_SIZE(ages_tg_diagnostic, 128);

/* ---- catalogue queries ----------------------------------------------------- *
 * Strings are static and live as long as the image (refetch after a swap). */
typedef struct ages_tg_op_info {
    uint32_t size; uint32_t version; /* caller sets; AGES_TG_OP_INFO_VERSION */
    uint32_t kind_id;
    uint32_t op_version;
    uint32_t input_count;
    uint32_t param_count;            /* pins are inputs, then params, then one output */
    uint32_t flags;                  /* AGES_TG_OP_* */
    int32_t  channels_rule;          /* AGES_TG_CHANNELS_* */
    const char* name;                /* "ages.tg.blend" */
    const char* display_name;
    const char* category;
    const char* description;
    const char* kernel_name;         /* "tg_blend"; "" for host ops */
} ages_tg_op_info;
#define AGES_TG_OP_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_tg_op_info, 72);

typedef struct ages_tg_pin_info {
    uint32_t size; uint32_t version; /* caller sets; AGES_TG_PIN_INFO_VERSION */
    uint32_t name_id;
    int32_t  type;
    int32_t  pin_class;              /* AGES_TG_PIN_INPUT/PARAM/OUTPUT */
    uint32_t enum_id;
    uint32_t flags;                  /* AGES_TG_PIN_* flags */
    uint32_t _pad0;
    float    def_value[4];
    float    min_value;
    float    max_value;
    const char* name;
    const char* display_name;
    const char* description;
} ages_tg_pin_info;
#define AGES_TG_PIN_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_tg_pin_info, 80);

typedef struct ages_tg_enum_entry {
    int32_t  value;
    uint32_t name_id;
    const char* name;
    const char* display_name;
} ages_tg_enum_entry;
AGES_ASSERT_SIZE(ages_tg_enum_entry, 24);

/* ---- graphs, images, instances --------------------------------------------- */
typedef struct ages_tg_graph_info {
    uint32_t size; uint32_t version; /* caller sets; AGES_TG_GRAPH_INFO_VERSION */
    uint64_t graph_id;
    uint64_t content_hash;
    uint32_t node_count;
    uint32_t param_count;
    uint32_t output_count;
    uint32_t instance_count;
    int32_t  default_log2_width;
    int32_t  default_log2_height;
} ages_tg_graph_info;
#define AGES_TG_GRAPH_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_tg_graph_info, 48);

/* `name` points into the registered graph: valid until it is replaced or
 * unregistered. */
typedef struct ages_tg_param_info {
    const char* name;
    uint32_t name_id;
    int32_t  type;
    uint32_t enum_id;
    uint32_t flags;
    float    def_value[4];
    float    min_value;
    float    max_value;
} ages_tg_param_info;
AGES_ASSERT_SIZE(ages_tg_param_info, 48);

typedef struct ages_tg_output_info {
    const char* name;
    uint32_t name_id;
    int32_t  format;
    int32_t  log2_width;
    int32_t  log2_height;
    uint32_t flags;                  /* AGES_TG_OUTPUT_* */
    int32_t  channels;               /* 1 or 4 */
} ages_tg_output_info;
AGES_ASSERT_SIZE(ages_tg_output_info, 32);

typedef struct ages_tg_image_desc {
    uint32_t size; uint32_t version; /* AGES_TG_IMAGE_DESC_VERSION */
    uint32_t width;                  /* any size; resampled on import */
    uint32_t height;
    int32_t  format;                 /* AGES_TG_FORMAT_* */
    uint32_t flags;                  /* 0 */
    uint64_t content_version;        /* host bumps it when the pixels change */
} ages_tg_image_desc;
#define AGES_TG_IMAGE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_tg_image_desc, 32);

typedef struct ages_tg_instance_desc {
    uint32_t size; uint32_t version; /* AGES_TG_INSTANCE_DESC_VERSION */
    uint64_t graph_id;
    uint64_t user;                   /* echoed by instance_info */
    uint32_t seed;                   /* mixed into every node seed */
    uint32_t flags;                  /* 0 */
    int32_t  log2_width;             /* 0 = graph default */
    int32_t  log2_height;
} ages_tg_instance_desc;
#define AGES_TG_INSTANCE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_tg_instance_desc, 40);

typedef struct ages_tg_instance_info {
    uint32_t size; uint32_t version; /* caller sets; AGES_TG_INSTANCE_INFO_VERSION */
    uint64_t graph_id;
    uint64_t user;
    uint32_t seed;
    uint32_t param_count;
    int32_t  log2_width;             /* resolved */
    int32_t  log2_height;
    uint64_t revision;               /* bumped by every change that can alter pixels */
} ages_tg_instance_info;
#define AGES_TG_INSTANCE_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_tg_instance_info, 48);

typedef struct ages_tg_param_value {
    uint32_t name_id;
    int32_t  type;                   /* must match the parameter */
    uint64_t ref_id;                 /* IMAGE_REF: image id (0 = none) */
    float    value[4];               /* others; INT/BOOL/ENUM as float */
} ages_tg_param_value;
AGES_ASSERT_SIZE(ages_tg_param_value, 32);

/* ---- plans ----------------------------------------------------------------- */
#define AGES_TG_PLAN_FORCE 1u /* ignore cached results */

typedef struct ages_tg_plan_request {
    uint32_t size; uint32_t version; /* AGES_TG_PLAN_REQUEST_VERSION */
    uint32_t flags;                  /* AGES_TG_PLAN_* */
    uint32_t preview_count;          /* <= AGES_TG_MAX_PREVIEWS */
    uint64_t output_mask;            /* bit i = graph output i; 0 = all */
    const uint64_t* preview_nodes;   /* node uids whose results are also kept */
    int32_t  max_log2;               /* clamp every size (editor previews); 0 = no clamp */
    uint32_t _pad0;
} ages_tg_plan_request;
#define AGES_TG_PLAN_REQUEST_VERSION 1u
AGES_ASSERT_SIZE(ages_tg_plan_request, 40);

typedef struct ages_tg_plan_info {
    uint32_t size; uint32_t version; /* caller sets; AGES_TG_PLAN_INFO_VERSION */
    uint64_t serial;                 /* names this plan; never 0 */
    uint32_t resource_op_count;
    uint32_t pass_count;             /* 0 = everything was cached */
    uint32_t output_count;           /* requested outputs + previews */
    uint32_t data_bytes;
    uint32_t nodes_needed;
    uint32_t nodes_reused;
    uint64_t pool_bytes;             /* after this plan */
    uint64_t peak_bytes;
} ages_tg_plan_info;
#define AGES_TG_PLAN_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_tg_plan_info, 56);

#define AGES_TG_RESOURCE_CREATE  1
#define AGES_TG_RESOURCE_DESTROY 2

/* Apply all resource ops in order before running the first pass, even if the
 * plan is then cancelled: the library's pool already counts them. */
typedef struct ages_tg_resource_op {
    int32_t  kind;                   /* AGES_TG_RESOURCE_* */
    uint32_t resource_id;            /* dense, small, reused after DESTROY */
    uint32_t width;
    uint32_t height;
    int32_t  format;                 /* never AUTO */
    uint32_t flags;                  /* 0 */
} ages_tg_resource_op;
AGES_ASSERT_SIZE(ages_tg_resource_op, 24);

#define AGES_TG_PASS_KERNEL 0 /* data: ages_tg_constants */
#define AGES_TG_PASS_UPLOAD 1 /* data: width * height RGBA32F texels to write to output */
#define AGES_TG_PASS_IMPORT 2 /* data: ages_tg_import_data; resample the image into output */
#define AGES_TG_PASS_HOST   3 /* data: ages_tg_host_data; the host renders into output */

typedef struct ages_tg_pass {
    uint64_t node_uid;
    uint32_t kernel_id;              /* KERNEL: ages_name_id(kernel name); HOST: the op's
                                        kind_id; IMPORT and UPLOAD: 0 */
    int32_t  kind;                   /* AGES_TG_PASS_* */
    uint32_t width;                  /* full output size */
    uint32_t height;
    uint32_t tile_x;                 /* dispatch rectangle */
    uint32_t tile_y;
    uint32_t tile_width;
    uint32_t tile_height;
    uint32_t output;                 /* resource id */
    uint32_t input_count;
    uint32_t inputs[AGES_TG_MAX_OP_INPUTS]; /* resource id, or AGES_TG_NONE (constant) */
    uint32_t data_offset;            /* into plan_data; 8-byte aligned */
    uint32_t data_size;
    uint32_t flags;                  /* 0 */
    uint32_t _pad0;
} ages_tg_pass;
AGES_ASSERT_SIZE(ages_tg_pass, 96);

/* The constant block of every kernel (HLSL cbuffer AgesTg in
 * ages_tg_bindings.hlsl). */
typedef struct ages_tg_constants {
    float    size[4];                /* width, height, 1/width, 1/height */
    uint32_t tile[4];                /* x, y, width, height */
    uint32_t info[4];                /* seed, input masks, variant, pass index; masks: bit k = input
                                        k is a constant, bit 8+k = input k is a single-channel texture */
    float    const_value[32];        /* 8 x float4 */
    float    param[64];              /* 16 x float4; INT/BOOL/ENUM slots hold uint bits */
} ages_tg_constants;
AGES_ASSERT_SIZE(ages_tg_constants, 432);

typedef struct ages_tg_import_data {
    uint64_t image_id;
    uint64_t content_version;
} ages_tg_import_data;
AGES_ASSERT_SIZE(ages_tg_import_data, 16);

typedef struct ages_tg_host_data {
    uint64_t host_id;
    ages_tg_constants constants;
} ages_tg_host_data;
AGES_ASSERT_SIZE(ages_tg_host_data, 440);

typedef struct ages_tg_plan_output {
    uint64_t node_uid;               /* the producing node */
    uint32_t output_index;           /* graph output, or AGES_TG_NONE for a preview */
    uint32_t name_id;
    uint32_t resource_id;            /* valid once its passes are committed, until the
                                        next plan_begin: copy outputs you keep */
    uint32_t width;
    uint32_t height;
    int32_t  format;
    uint32_t flags;                  /* AGES_TG_OUTPUT_* */
    uint32_t _pad0;
} ages_tg_plan_output;
AGES_ASSERT_SIZE(ages_tg_plan_output, 40);

#define AGES_TG_END_CANCEL 1u /* drop passes that were not committed */

typedef struct ages_tg_cache_info {
    uint32_t size; uint32_t version; /* caller sets; AGES_TG_CACHE_INFO_VERSION */
    uint64_t budget_bytes;
    uint64_t used_bytes;
    uint32_t resource_count;
    uint32_t committed_count;
} ages_tg_cache_info;
#define AGES_TG_CACHE_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_tg_cache_info, 32);

/* ---- function table -------------------------------------------------------- */
typedef struct ages_tg_api {
    uint32_t size; uint32_t version; /* sizeof(ages_tg_api), AGES_TG_API_MINOR */

    /* READ: the node catalogue, in a stable order within one image. */
    ages_result (AGES_CALL *op_count)(ages_plugin_ctx* ctx, uint32_t* out_count);
    ages_result (AGES_CALL *op_info)(ages_plugin_ctx* ctx, uint32_t op_index, ages_tg_op_info* out_info);
    ages_result (AGES_CALL *op_pin)(ages_plugin_ctx* ctx, uint32_t op_index, uint32_t pin, ages_tg_pin_info* out_pin);
    ages_result (AGES_CALL *enum_entries)(ages_plugin_ctx* ctx, uint32_t enum_id, uint32_t first, uint32_t count,
                                          ages_tg_enum_entry* out_entries, uint32_t* out_total);

    /* READ: validate a blob without registering it. Writes up to `capacity`
     * diagnostics; *out_count is the total found. AGES_OK even when there are
     * errors. out_diags may be null when capacity is 0. */
    ages_result (AGES_CALL *graph_diagnose)(ages_plugin_ctx* ctx, ages_cview blob, ages_tg_diagnostic* out_diags,
                                            uint32_t capacity, uint32_t* out_count);
    /* MAIN: validate and copy. Replacing an id keeps its instances: parameter
     * values are matched by name id and type, the rest take defaults.
     * AGES_ERR_STATE while a plan of one of its instances is open. */
    ages_result (AGES_CALL *graph_register)(ages_plugin_ctx* ctx, uint64_t graph_id, ages_cview blob);
    /* MAIN: AGES_ERR_STATE while an instance uses the graph. */
    ages_result (AGES_CALL *graph_unregister)(ages_plugin_ctx* ctx, uint64_t graph_id);
    /* READ */
    ages_result (AGES_CALL *graph_info)(ages_plugin_ctx* ctx, uint64_t graph_id, ages_tg_graph_info* out_info);
    ages_result (AGES_CALL *graph_params)(ages_plugin_ctx* ctx, uint64_t graph_id, uint32_t first, uint32_t count,
                                          ages_tg_param_info* out_params, uint32_t* out_total);
    ages_result (AGES_CALL *graph_outputs)(ages_plugin_ctx* ctx, uint64_t graph_id, uint32_t first, uint32_t count,
                                           ages_tg_output_info* out_outputs, uint32_t* out_total);

    /* MAIN: describe a host texture that image nodes may read. Registering an id
     * again updates it (bump content_version when pixels change). */
    ages_result (AGES_CALL *image_register)(ages_plugin_ctx* ctx, uint64_t image_id, const ages_tg_image_desc* desc);
    ages_result (AGES_CALL *image_unregister)(ages_plugin_ctx* ctx, uint64_t image_id);

    /* MAIN */
    ages_result (AGES_CALL *instance_create)(ages_plugin_ctx* ctx, const ages_tg_instance_desc* desc,
                                             ages_tg_instance* out_instance);
    ages_result (AGES_CALL *instance_destroy)(ages_plugin_ctx* ctx, ages_tg_instance instance);
    /* MAIN: values are clamped to the parameter range. Unknown names or wrong
     * types are skipped and the first error is returned. */
    ages_result (AGES_CALL *instance_set_params)(ages_plugin_ctx* ctx, ages_tg_instance instance,
                                                 const ages_tg_param_value* values, uint32_t count);
    ages_result (AGES_CALL *instance_set_size)(ages_plugin_ctx* ctx, ages_tg_instance instance, int32_t log2_width,
                                               int32_t log2_height);
    /* READ */
    ages_result (AGES_CALL *instance_info)(ages_plugin_ctx* ctx, ages_tg_instance instance,
                                           ages_tg_instance_info* out_info);
    ages_result (AGES_CALL *instance_params)(ages_plugin_ctx* ctx, ages_tg_instance instance, uint32_t first,
                                             uint32_t count, ages_tg_param_value* out_values, uint32_t* out_total);

    /* MAIN: build the plan. One plan may be open per context. On failure nothing
     * changes. */
    ages_result (AGES_CALL *plan_begin)(ages_plugin_ctx* ctx, ages_tg_instance instance,
                                        const ages_tg_plan_request* request, ages_tg_plan_info* out_info);
    /* READ, on the open plan. */
    ages_result (AGES_CALL *plan_resource_ops)(ages_plugin_ctx* ctx, uint64_t serial, uint32_t first, uint32_t count,
                                               ages_tg_resource_op* out_ops);
    ages_result (AGES_CALL *plan_passes)(ages_plugin_ctx* ctx, uint64_t serial, uint32_t first, uint32_t count,
                                         ages_tg_pass* out_passes);
    /* READ: the pointer stays valid until plan_end. */
    ages_result (AGES_CALL *plan_data)(ages_plugin_ctx* ctx, uint64_t serial, const void** out_data,
                                       uint64_t* out_size);
    ages_result (AGES_CALL *plan_outputs)(ages_plugin_ctx* ctx, uint64_t serial, uint32_t first, uint32_t count,
                                          ages_tg_plan_output* out_outputs);
    /* MAIN: the host has run passes [0, passes_done). Monotonic. */
    ages_result (AGES_CALL *plan_commit)(ages_plugin_ctx* ctx, uint64_t serial, uint32_t passes_done);
    /* MAIN: close the plan. Without AGES_TG_END_CANCEL every pass must be
     * committed (else AGES_ERR_STATE). */
    ages_result (AGES_CALL *plan_end)(ages_plugin_ctx* ctx, uint64_t serial, uint32_t flags);

    /* MAIN: pool budget and dispatch tile size. Takes effect at the next plan. */
    ages_result (AGES_CALL *cache_set_budget)(ages_plugin_ctx* ctx, uint64_t budget_bytes, uint32_t tile_log2);
    /* READ */
    ages_result (AGES_CALL *cache_info)(ages_plugin_ctx* ctx, ages_tg_cache_info* out_info);
    /* MAIN: forget every pooled resource and drop the open plan, without DESTROY
     * ops: the host releases all its textures itself (device loss, reload). */
    ages_result (AGES_CALL *cache_invalidate)(ages_plugin_ctx* ctx);
} ages_tg_api;
AGES_ASSERT_SIZE(ages_tg_api, 8 + 28 * 8);

AGES_END_C

#endif /* AGES_TEXGRAPH_H */
