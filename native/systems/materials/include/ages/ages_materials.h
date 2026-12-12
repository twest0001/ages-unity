/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_materials.h - layered BSDF materials, material layers, layer blends and
 * material instances. Public C API of the "materials" system library
 * (docs/systems/materials/DESIGN.md). Lead-owned contract.
 *
 * The library is the CPU half only. The host registers layer, blend and material
 * documents; the library compiles a material into
 *   - a TOPOLOGY (what the shader must do), identified by a 64-bit hash, from
 *     which it generates engine-neutral HLSL text (topology_hlsl), and
 *   - a PARAMETER BLOCK of float4 (the numbers), laid out as
 *       ages_mat_gpu_header, ages_mat_gpu_slab[slab_count], ages_mat_gpu_blend[blend_count]
 *     which the host copies into a GPU buffer as-is.
 * Parameter edits change the block only, never the topology.
 *
 * Documents are assets: the host registers them with its own ids (non-zero) and
 * registers them again after a hot-swap. Instances and their overrides are the
 * only live state; their handles survive a swap.
 *
 * Threading (ARCHITECTURE section 4):
 *   MAIN  never concurrent with any other call into this system;
 *   READ  concurrent with other READ calls. A READ call never compiles: an
 *         instance or material that is not compiled returns AGES_ERR_STATE.
 *   MAIN calls that change an instance (or a document it uses) recompile it
 *   before returning, so instances are READ-ready after any MAIN call.
 * There are no RANGE entry points and no parallel_for use.
 *
 * Colours are linear Rec.709. Lengths are metres whatever the host unit
 * (thickness, mean free path); thin-film thickness is nanometres. Angles are radians.
 *
 * Every table function takes the plugin context first and returns ages_result.
 * Output structs that start with size, version: the caller sets both first.
 */
#ifndef AGES_MATERIALS_H
#define AGES_MATERIALS_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_MAT_API_MAJOR 1u
#define AGES_MAT_API_MINOR 0u
#define AGES_MAT_STATE_SCHEMA 1u

/* Limits (also answered by desc->query with the lower-case names). */
#define AGES_MAT_MAX_ENTRIES 8u      /* "max_entries": layers listed in one material */
#define AGES_MAT_MAX_SLABS 16u       /* "max_slabs": layers after expanding sub-materials */
#define AGES_MAT_MAX_CLOSURES 8u     /* "max_closures": BSDFs per pixel */
#define AGES_MAT_MAX_TEXTURES 16u    /* "max_textures": per compiled material */
#define AGES_MAT_MAX_DEPTH 4u        /* "max_depth": sub-material nesting, the root counts as 1 */
#define AGES_MAT_MAX_ASSETS 4096u    /* per document kind */
#define AGES_MAT_MAX_INSTANCES 65536u
#define AGES_MAT_MAX_OVERRIDES 256u   /* parameter overrides per instance */
#define AGES_MAT_MAX_SWITCHES 16u     /* layer switches per instance */
#define AGES_MAT_MAX_TOPOLOGIES 4096u /* distinct topologies per context */
/* desc->query("gpu_layout") answers sizeof(ages_mat_gpu_slab); a host refuses a
 * library whose layout differs from its compiled shaders. */

/* System errors. */
#define AGES_MAT_ERR_MISSING_ASSET    -100 /* a layer, blend or material id is not registered */
#define AGES_MAT_ERR_CYCLE            -101 /* a material contains itself */
#define AGES_MAT_ERR_TOO_DEEP         -102 /* more than AGES_MAT_MAX_DEPTH */
#define AGES_MAT_ERR_TOO_MANY_SLABS   -103
#define AGES_MAT_ERR_TOO_MANY_TEXTURES -104
#define AGES_MAT_ERR_EMPTY            -105 /* no enabled layer */

AGES_DEFINE_HANDLE(ages_mat_instance);

typedef struct ages_mat_f4 { float x, y, z, w; } ages_mat_f4;
AGES_ASSERT_SIZE(ages_mat_f4, 16);

/* ---- slab attributes ------------------------------------------------------ */
/* Values are float4; scalar attributes use x, colours xyz. Default in brackets.
 * An attribute with a texture and no listed value uses 1 (the texture alone). */
#define AGES_MAT_ATTR_DIFFUSE_ALBEDO   0  /* [0.18] base colour when the layer is METALLIC */
#define AGES_MAT_ATTR_F0               1  /* [0.04] ignored when METALLIC */
#define AGES_MAT_ATTR_F90              2  /* [1] */
#define AGES_MAT_ATTR_ROUGHNESS        3  /* [0.5] 0..1, perceptual */
#define AGES_MAT_ATTR_ANISOTROPY       4  /* [0] -1..1 */
#define AGES_MAT_ATTR_ROUGHNESS2       5  /* [0.5] second specular lobe */
#define AGES_MAT_ATTR_ROUGHNESS2_WEIGHT 6 /* [0] 0..1 */
#define AGES_MAT_ATTR_NORMAL           7  /* [(0,0,1)] tangent space; from a texture only */
#define AGES_MAT_ATTR_NORMAL_STRENGTH  8  /* [1] */
#define AGES_MAT_ATTR_COVERAGE         9  /* [1] 0..1 */
#define AGES_MAT_ATTR_EMISSIVE         10 /* [0] linear, >= 0 */
#define AGES_MAT_ATTR_OCCLUSION        11 /* [1] 0..1 */
#define AGES_MAT_ATTR_MEAN_FREE_PATH   12 /* [0] metres per channel; 0 = opaque */
#define AGES_MAT_ATTR_THICKNESS        13 /* [0.001] metres */
#define AGES_MAT_ATTR_FUZZ_AMOUNT      14 /* [0] 0..1 */
#define AGES_MAT_ATTR_FUZZ_COLOR       15 /* [0] */
#define AGES_MAT_ATTR_FUZZ_ROUGHNESS   16 /* [0.5] */
#define AGES_MAT_ATTR_FILM_THICKNESS   17 /* [0] nanometres */
#define AGES_MAT_ATTR_FILM_IOR         18 /* [1.4] 1..3 */
#define AGES_MAT_ATTR_METALLIC         19 /* [0] METALLIC layers only */
#define AGES_MAT_ATTR_SPECULAR         20 /* [0.5] METALLIC layers only: F0 = 0.08 * specular */
#define AGES_MAT_ATTR_COUNT            21

typedef struct ages_mat_attr_value {
    uint32_t    attr;   /* AGES_MAT_ATTR_* */
    uint32_t    _pad0;
    ages_mat_f4 value;
} ages_mat_attr_value;
AGES_ASSERT_SIZE(ages_mat_attr_value, 24);

/* ---- textures ------------------------------------------------------------- */
#define AGES_MAT_CHANNELS_RGBA 0u
#define AGES_MAT_CHANNEL_R     1u
#define AGES_MAT_CHANNEL_G     2u
#define AGES_MAT_CHANNEL_B     3u
#define AGES_MAT_CHANNEL_A     4u

#define AGES_MAT_TEX_SRGB    (1u << 0) /* informational: the host samples it as sRGB */
#define AGES_MAT_TEX_NORMAL  (1u << 1) /* tangent-space normal map; the host adapter unpacks it */

typedef struct ages_mat_texture_binding {
    uint32_t attr;        /* AGES_MAT_ATTR_*; multiplies the value (NORMAL: replaces it) */
    uint32_t texture_id;  /* host id, non-zero */
    uint32_t channels;    /* AGES_MAT_CHANNEL*; scalar attributes use one channel */
    uint32_t uv_set;      /* 0 or 1 */
    uint32_t flags;       /* AGES_MAT_TEX_* */
} ages_mat_texture_binding;
AGES_ASSERT_SIZE(ages_mat_texture_binding, 20);

/* ---- layer (one slab) ------------------------------------------------------ */
/* Feature flags are structural: they choose shader code, so they are part of the
 * topology. An attribute of a disabled feature is ignored. */
#define AGES_MAT_LAYER_METALLIC    (1u << 0) /* metalness workflow, converted in the shader */
#define AGES_MAT_LAYER_ANISOTROPY  (1u << 1)
#define AGES_MAT_LAYER_SECOND_LOBE (1u << 2)
#define AGES_MAT_LAYER_FUZZ        (1u << 3)
#define AGES_MAT_LAYER_THIN_FILM   (1u << 4)
#define AGES_MAT_LAYER_SUBSURFACE  (1u << 5) /* mean free path and thickness */
#define AGES_MAT_LAYER_UNLIT       (1u << 6) /* emissive only */
#define AGES_MAT_LAYER_ALL         0x7Fu

typedef struct ages_mat_layer_desc {
    uint32_t size; uint32_t version;        /* AGES_MAT_LAYER_DESC_VERSION */
    uint32_t flags;                         /* AGES_MAT_LAYER_* */
    uint32_t attr_count;
    uint32_t texture_count;                 /* at most one binding per attribute */
    uint32_t _pad0;
    const ages_mat_attr_value* attrs;       /* attributes not listed keep their default */
    const ages_mat_texture_binding* textures;
    float uv_scale[2];
    float uv_offset[2];
} ages_mat_layer_desc;
#define AGES_MAT_LAYER_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_mat_layer_desc, 56);

/* ---- blend (the mask of one step) ------------------------------------------ */
#define AGES_MAT_MASK_CONSTANT     0 /* weight */
#define AGES_MAT_MASK_TEXTURE      1
#define AGES_MAT_MASK_VERTEX_COLOR 2 /* channel R..A */
#define AGES_MAT_MASK_HEIGHT       3 /* texture channel as height, sharpened by contrast */
#define AGES_MAT_MASK_SLOPE        4 /* dot(world normal, space up) remapped from [slope_min, slope_max] */

typedef struct ages_mat_blend_desc {
    uint32_t size; uint32_t version;   /* AGES_MAT_BLEND_DESC_VERSION */
    int32_t  mask_source;              /* AGES_MAT_MASK_* */
    uint32_t channel;                  /* AGES_MAT_CHANNEL_R..A */
    uint32_t texture_id;               /* TEXTURE and HEIGHT; else 0 */
    uint32_t uv_set;
    float    weight;                   /* multiplies the mask, 0..1 */
    float    contrast;                 /* >= 0, 0 = none */
    float    bias;                     /* added before contrast */
    float    slope_min;
    float    slope_max;
    uint32_t _pad0;
    uint64_t attr_mask;                /* bit per AGES_MAT_ATTR_*: what OP_BLEND touches; 0 = all */
} ages_mat_blend_desc;
#define AGES_MAT_BLEND_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_mat_blend_desc, 56);

/* ---- material --------------------------------------------------------------- */
#define AGES_MAT_OP_BLEND      0 /* mix attributes: one closure (material layer blend) */
#define AGES_MAT_OP_HORIZONTAL 1 /* two closures side by side, by coverage */
#define AGES_MAT_OP_VERTICAL   2 /* the new layer lies on top and attenuates what is below */
#define AGES_MAT_OP_ADD        3

#define AGES_MAT_ENTRY_SUBMATERIAL (1u << 0) /* source_id is a material id */
#define AGES_MAT_ENTRY_DISABLED    (1u << 1) /* off unless an instance switches it on */

typedef struct ages_mat_entry {
    uint32_t source_id;  /* layer id, or material id with ENTRY_SUBMATERIAL */
    uint32_t blend_id;   /* 0 = constant mask 1 */
    int32_t  op;         /* AGES_MAT_OP_*; ignored on the first enabled entry (the base) */
    uint32_t flags;      /* AGES_MAT_ENTRY_* */
} ages_mat_entry;
AGES_ASSERT_SIZE(ages_mat_entry, 16);

#define AGES_MAT_BLEND_OPAQUE      0
#define AGES_MAT_BLEND_MASKED      1
#define AGES_MAT_BLEND_TRANSLUCENT 2

#define AGES_MAT_MATERIAL_TWO_SIDED (1u << 0)

typedef struct ages_mat_material_desc {
    uint32_t size; uint32_t version;   /* AGES_MAT_MATERIAL_DESC_VERSION */
    int32_t  blend_mode;               /* AGES_MAT_BLEND_* */
    uint32_t flags;                    /* AGES_MAT_MATERIAL_* */
    float    alpha_cutoff;             /* MASKED */
    uint32_t entry_count;              /* 1 .. AGES_MAT_MAX_ENTRIES */
    const ages_mat_entry* entries;     /* base first */
} ages_mat_material_desc;
#define AGES_MAT_MATERIAL_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_mat_material_desc, 32);

/* A sub-material's own blend_mode, flags and alpha_cutoff are ignored. */

/* ---- compile ----------------------------------------------------------------- */
typedef struct ages_mat_compile_options {
    uint32_t size; uint32_t version;   /* AGES_MAT_COMPILE_OPTIONS_VERSION */
    uint32_t max_closures;             /* 1..AGES_MAT_MAX_CLOSURES; 0 = the maximum */
    uint32_t feature_mask;             /* AGES_MAT_LAYER_* allowed; METALLIC is always allowed */
} ages_mat_compile_options;
#define AGES_MAT_COMPILE_OPTIONS_VERSION 1u
AGES_ASSERT_SIZE(ages_mat_compile_options, 16);

typedef struct ages_mat_compiled {
    uint32_t size; uint32_t version;   /* AGES_MAT_COMPILED_VERSION */
    uint64_t topology_hash;
    uint32_t closure_count;
    uint32_t slab_count;
    uint32_t blend_count;
    uint32_t texture_count;
    uint32_t param_f4_count;
    uint32_t folded_ops;               /* operators turned into blends to fit max_closures */
    uint32_t features;                 /* union of AGES_MAT_LAYER_* in use */
    int32_t  blend_mode;
    uint32_t flags;                    /* AGES_MAT_MATERIAL_* */
    uint32_t _pad0;
} ages_mat_compiled;
#define AGES_MAT_COMPILED_VERSION 1u
AGES_ASSERT_SIZE(ages_mat_compiled, 56);

/* ---- instance overrides ------------------------------------------------------- */
/* entry_path names a layer through sub-materials: byte k (low first) holds the
 * entry index + 1 at depth k; the first zero byte ends the path. Entry 2 of the
 * root is 0x03; entry 0 inside it is 0x0103. 0 names the material itself. */
#define AGES_MAT_TARGET_ATTR           0 /* index = AGES_MAT_ATTR_* */
#define AGES_MAT_TARGET_BLEND_WEIGHT   1 /* value.x */
#define AGES_MAT_TARGET_BLEND_CONTRAST 2
#define AGES_MAT_TARGET_BLEND_BIAS     3
#define AGES_MAT_TARGET_ALPHA_CUTOFF   4 /* entry_path = 0 */

typedef struct ages_mat_param {
    uint32_t    entry_path;
    int32_t     target;    /* AGES_MAT_TARGET_* */
    uint32_t    index;     /* attribute for TARGET_ATTR, else 0 */
    uint32_t    _pad0;
    ages_mat_f4 value;
} ages_mat_param;
AGES_ASSERT_SIZE(ages_mat_param, 32);

/* Replaces every use of default_id (a texture named by the documents). Topology
 * slots are assigned from default ids, so an override never changes the shader.
 * texture_id 0 removes the override. */
typedef struct ages_mat_texture_override {
    uint32_t default_id;
    uint32_t texture_id;
} ages_mat_texture_override;
AGES_ASSERT_SIZE(ages_mat_texture_override, 8);

typedef struct ages_mat_texture_slot {
    uint32_t texture_id;  /* effective, after overrides */
    uint32_t default_id;
    uint32_t flags;       /* AGES_MAT_TEX_* */
    uint32_t _pad0;
} ages_mat_texture_slot;
AGES_ASSERT_SIZE(ages_mat_texture_slot, 16);

#define AGES_MAT_DIRTY_PARAMS   (1u << 0)
#define AGES_MAT_DIRTY_TEXTURES (1u << 1)
#define AGES_MAT_DIRTY_TOPOLOGY (1u << 2) /* hash changed: the host needs another shader */
#define AGES_MAT_DIRTY_FAILED   (1u << 3) /* does not compile; keep the last block */

typedef struct ages_mat_dirty {
    ages_mat_instance instance;
    uint32_t flags;       /* AGES_MAT_DIRTY_* */
    int32_t  error;       /* ages_result of the failed compile, else AGES_OK */
} ages_mat_dirty;
AGES_ASSERT_SIZE(ages_mat_dirty, 16);

typedef struct ages_mat_stats {
    uint32_t size; uint32_t version;   /* AGES_MAT_STATS_VERSION */
    uint32_t layer_count;
    uint32_t blend_count;
    uint32_t material_count;
    uint32_t instance_count;
    uint32_t topology_count;
    uint32_t _pad0;
} ages_mat_stats;
#define AGES_MAT_STATS_VERSION 1u
AGES_ASSERT_SIZE(ages_mat_stats, 32);

/* ---- GPU parameter block ------------------------------------------------------- */
/* float4 only, so the C layout is the StructuredBuffer<float4> layout. */
typedef struct ages_mat_gpu_header {
    ages_mat_f4 info;  /* x alpha cutoff, y slab count, z blend count, w material flags */
    ages_mat_f4 up;    /* xyz ages_space.up (slope masks) */
} ages_mat_gpu_header;
AGES_ASSERT_SIZE(ages_mat_gpu_header, 32);

typedef struct ages_mat_gpu_slab {
    ages_mat_f4 diffuse_coverage;   /* rgb diffuse albedo or base colour, a coverage */
    ages_mat_f4 f0_roughness;
    ages_mat_f4 f90_anisotropy;
    ages_mat_f4 lobe2;              /* x roughness2, y weight, z normal strength, w occlusion */
    ages_mat_f4 fuzz;               /* rgb colour, a amount */
    ages_mat_f4 mfp_fuzz_roughness; /* rgb mean free path (m), a fuzz roughness */
    ages_mat_f4 emissive_thickness; /* rgb emissive, a thickness (m) */
    ages_mat_f4 metal_film;         /* x metallic, y specular, z film thickness (nm), w film IOR */
    ages_mat_f4 uv;                 /* xy scale, zw offset */
} ages_mat_gpu_slab;
AGES_ASSERT_SIZE(ages_mat_gpu_slab, 144);

typedef struct ages_mat_gpu_blend {
    ages_mat_f4 mask;   /* x weight, y contrast, z bias, w unused */
    ages_mat_f4 slope;  /* x min, y max */
} ages_mat_gpu_blend;
AGES_ASSERT_SIZE(ages_mat_gpu_blend, 32);

#define AGES_MAT_PARAM_HEADER_F4 2u
#define AGES_MAT_PARAM_SLAB_F4   9u
#define AGES_MAT_PARAM_BLEND_F4  2u
#define AGES_MAT_MAX_PARAM_F4    176u /* header + 16 slabs + 15 blends */

/* ---- function table ----------------------------------------------------------- */
/* "set" with an id already registered replaces the document. Removing a document
 * that something still uses is allowed: users report MISSING_ASSET until it is
 * registered again. Descriptions are copied; no pointer is kept. */
typedef struct ages_materials_api {
    uint32_t size; uint32_t version;   /* = AGES_MAT_API_MINOR */
    /* MAIN: documents */
    ages_result (AGES_CALL *layer_set)(ages_plugin_ctx* ctx, uint32_t layer_id, const ages_mat_layer_desc* desc);
    ages_result (AGES_CALL *layer_remove)(ages_plugin_ctx* ctx, uint32_t layer_id);
    ages_result (AGES_CALL *blend_set)(ages_plugin_ctx* ctx, uint32_t blend_id, const ages_mat_blend_desc* desc);
    ages_result (AGES_CALL *blend_remove)(ages_plugin_ctx* ctx, uint32_t blend_id);
    ages_result (AGES_CALL *material_set)(ages_plugin_ctx* ctx, uint32_t material_id, const ages_mat_material_desc* desc);
    ages_result (AGES_CALL *material_remove)(ages_plugin_ctx* ctx, uint32_t material_id);
    /* MAIN: compile a material on its own (editor shader generation). options may be null. */
    ages_result (AGES_CALL *material_compile)(ages_plugin_ctx* ctx, uint32_t material_id,
                                              const ages_mat_compile_options* options, ages_mat_compiled* out);
    /* MAIN: instances. options may be null and are stored with the instance. */
    ages_result (AGES_CALL *instance_create)(ages_plugin_ctx* ctx, uint32_t material_id,
                                             const ages_mat_compile_options* options, ages_mat_instance* out);
    ages_result (AGES_CALL *instance_clone)(ages_plugin_ctx* ctx, ages_mat_instance source, ages_mat_instance* out);
    ages_result (AGES_CALL *instance_destroy)(ages_plugin_ctx* ctx, ages_mat_instance instance);
    ages_result (AGES_CALL *instance_reset)(ages_plugin_ctx* ctx, ages_mat_instance instance); /* drop overrides */
    /* The instance calls below store the change, then recompile. If the result does
     * not compile (a missing asset, no layer left on) the error is returned, the
     * change stays and the last good block is kept. set_params is all-or-nothing
     * for invalid items: one bad item applies none. */
    ages_result (AGES_CALL *instance_set_params)(ages_plugin_ctx* ctx, ages_mat_instance instance,
                                                 const ages_mat_param* params, uint32_t count);
    /* One override per item, for animating many instances at once. Bad items are
     * skipped; out_skipped may be null. */
    ages_result (AGES_CALL *set_params_batch)(ages_plugin_ctx* ctx, const ages_mat_instance* instances,
                                              const ages_mat_param* params, uint32_t count, uint32_t* out_skipped);
    ages_result (AGES_CALL *instance_set_textures)(ages_plugin_ctx* ctx, ages_mat_instance instance,
                                                   const ages_mat_texture_override* items, uint32_t count);
    ages_result (AGES_CALL *instance_set_layer)(ages_plugin_ctx* ctx, ages_mat_instance instance,
                                                uint32_t entry_path, uint32_t enabled);
    /* MAIN: instances changed since the last call. out_count = number written;
     * the rest stay queued. */
    ages_result (AGES_CALL *take_dirty)(ages_plugin_ctx* ctx, ages_mat_dirty* out, uint32_t capacity, uint32_t* out_count);
    /* READ */
    ages_result (AGES_CALL *instance_info)(ages_plugin_ctx* ctx, ages_mat_instance instance, ages_mat_compiled* out);
    /* BUFFER_TOO_SMALL: out_count holds the required count. */
    ages_result (AGES_CALL *instance_write_params)(ages_plugin_ctx* ctx, ages_mat_instance instance,
                                                   ages_mat_f4* out, uint32_t capacity, uint32_t* out_count);
    ages_result (AGES_CALL *instance_textures)(ages_plugin_ctx* ctx, ages_mat_instance instance,
                                               ages_mat_texture_slot* out, uint32_t capacity, uint32_t* out_count);
    /* UTF-8 HLSL for a topology some material or instance compiled to. out_size
     * includes the terminating NUL; out may be null to ask for the size. */
    ages_result (AGES_CALL *topology_hlsl)(ages_plugin_ctx* ctx, uint64_t topology_hash,
                                           char* out, uint64_t capacity, uint64_t* out_size);
    ages_result (AGES_CALL *stats)(ages_plugin_ctx* ctx, ages_mat_stats* out);
} ages_materials_api;

AGES_END_C

#endif /* AGES_MATERIALS_H */
