/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_custom.h - customizable characters: load a compiled model, set parameter
 * values, build meshes, textures and material values for them. Public C API of
 * the "custom" system library. The offline compiler that produces models is
 * ages_customc.h. Design: docs/systems/custom/DESIGN.md.
 *
 * This header is our own code. The library behind it contains code derived from
 * Unreal Engine 5.9 under the Unreal Engine EULA (native/systems/custom/epic/
 * and native/systems/custom/shared/epic/).
 *
 * Engine-neutral. Meshes come out in the space and units of the source meshes
 * the model was compiled from; nothing is converted. Image rows are in the
 * order of the source images.
 *
 * ---- Objects ---------------------------------------------------------------
 *   model     compiled, immutable, identified by a HOST-CHOSEN ages_asset_id
 *             (ages_anim_types.h conventions: ages_asset_header, untrusted).
 *   instance  one set of parameter values of a model. Saved in the state blob.
 *   build     one generation of an instance: snapshots its values, runs the
 *             model's program in steps, owns the results until release. Not
 *             saved: after a hot-swap every build handle is invalid.
 *
 * ---- Threading (docs/ARCHITECTURE.md section 4, plus OBJECT) ---------------
 *   MAIN    never concurrent with any other call into this system.
 *   OBJECT  build_step: reads its model and host images, writes its build.
 *           Different builds may step concurrently with each other and with READ.
 *   READ    result and info queries; concurrent with READ, and with OBJECT calls
 *           on other builds.
 *   Results never depend on worker count, step budget or timing.
 */
#ifndef AGES_CUSTOM_H
#define AGES_CUSTOM_H

#include "ages/ages_plugin.h"
#include "ages/ages_anim_types.h" /* ages_asset_id, ages_asset_header, AGES_ASSET_REG_* */

AGES_BEGIN_C

#define AGES_CUSTOM_API_MAJOR 1u
#define AGES_CUSTOM_API_MINOR 0u
#define AGES_CUSTOM_STATE_SCHEMA 1u

#define AGES_ASSET_CUSTOM_MODEL AGES_FOURCC('A','C','M','D')

/* Limits (also answered by desc->query under the lower-case names). */
#define AGES_CUSTOM_MAX_PARAMS 4096u
#define AGES_CUSTOM_MAX_STATES 64u
#define AGES_CUSTOM_MAX_UVS 4u
#define AGES_CUSTOM_MAX_INFLUENCES 8u
#define AGES_CUSTOM_MAX_IMAGE_SIZE 16384u
#define AGES_CUSTOM_MAX_LODS 8u
#define AGES_CUSTOM_NAME_SIZE 64u

/* System-specific results. */
#define AGES_CUSTOM_ERR_CANCELLED   -100
#define AGES_CUSTOM_ERR_UNSUPPORTED_OP -101 /* the model uses an operation this build lacks */
#define AGES_CUSTOM_ERR_BUDGET      -102 /* the memory budget would be exceeded */
#define AGES_CUSTOM_ERR_TOO_LARGE   -103 /* a limit above would be exceeded */
#define AGES_CUSTOM_PENDING          1   /* build_step: more work remains */

AGES_DEFINE_HANDLE(ages_custom_instance);
AGES_DEFINE_HANDLE(ages_custom_build);

/* ---- enums ------------------------------------------------------------------- */
#define AGES_CUSTOM_PARAM_BOOL 1      /* value.i: 0 or 1 */
#define AGES_CUSTOM_PARAM_ENUM 2      /* value.i: an option's value */
#define AGES_CUSTOM_PARAM_SCALAR 3    /* value.f[0] */
#define AGES_CUSTOM_PARAM_COLOR 4     /* value.f[0..3], linear RGBA */
#define AGES_CUSTOM_PARAM_IMAGE 5     /* value.ref: a host image id (M2) */
#define AGES_CUSTOM_PARAM_PROJECTOR 6 /* M2: set through an appended entry */

#define AGES_CUSTOM_FORMAT_L8 1
#define AGES_CUSTOM_FORMAT_RG8 2
#define AGES_CUSTOM_FORMAT_RGB8 3
#define AGES_CUSTOM_FORMAT_RGBA8 4
#define AGES_CUSTOM_FORMAT_BC1 5 /* BC formats: M2 */
#define AGES_CUSTOM_FORMAT_BC3 6
#define AGES_CUSTOM_FORMAT_BC4 7
#define AGES_CUSTOM_FORMAT_BC5 8

#define AGES_CUSTOM_VALUE_SCALAR 1
#define AGES_CUSTOM_VALUE_COLOR 2
#define AGES_CUSTOM_VALUE_IMAGE 3

#define AGES_CUSTOM_MESH_NORMALS 1u
#define AGES_CUSTOM_MESH_TANGENTS 2u
#define AGES_CUSTOM_MESH_COLORS 4u
#define AGES_CUSTOM_MESH_SKIN 8u

#define AGES_CUSTOM_BUILD_PARALLEL 1u /* fan out through host->parallel_for during build_step */

#define AGES_CUSTOM_BUILD_RUNNING 0
#define AGES_CUSTOM_BUILD_DONE 1
#define AGES_CUSTOM_BUILD_FAILED 2

/* ---- configuration ------------------------------------------------------------ */
typedef struct ages_custom_config {
    uint32_t size; uint32_t version; /* AGES_CUSTOM_CONFIG_VERSION */
    uint64_t memory_budget_bytes;    /* working memory of all builds; 0 = unlimited */
    uint32_t flags;                  /* 0 */
    uint32_t _pad0;
} ages_custom_config;
#define AGES_CUSTOM_CONFIG_VERSION 1u
AGES_ASSERT_SIZE(ages_custom_config, 24);

/* ---- model information ---------------------------------------------------------- */
typedef struct ages_custom_model_info {
    uint32_t size; uint32_t version; /* set by the caller: AGES_CUSTOM_MODEL_INFO_VERSION */
    uint32_t param_count;
    uint32_t state_count;            /* at least 1: state 0 is the default */
    uint32_t component_count;
    uint32_t op_count;
    uint64_t content_hash;
} ages_custom_model_info;
#define AGES_CUSTOM_MODEL_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_custom_model_info, 32);

typedef struct ages_custom_value {
    int32_t type;                    /* AGES_CUSTOM_PARAM_* */
    int32_t i;
    float f[4];
    uint64_t ref;
} ages_custom_value;
AGES_ASSERT_SIZE(ages_custom_value, 32);

typedef struct ages_custom_param_info {
    uint32_t size; uint32_t version; /* set by the caller: AGES_CUSTOM_PARAM_INFO_VERSION */
    uint32_t name_id;
    int32_t type;                    /* AGES_CUSTOM_PARAM_* */
    uint32_t option_count;           /* ENUM only */
    uint32_t flags;                  /* 0 */
    float min_value;                 /* SCALAR slider range */
    float max_value;
    ages_custom_value default_value;
    char name[64];                   /* UTF-8, NUL-terminated */
} ages_custom_param_info;
#define AGES_CUSTOM_PARAM_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_custom_param_info, 128);

typedef struct ages_custom_option {
    uint32_t name_id;
    int32_t value;
    char name[64];
} ages_custom_option;
AGES_ASSERT_SIZE(ages_custom_option, 72);

typedef struct ages_custom_state_info {
    uint32_t size; uint32_t version; /* set by the caller: AGES_CUSTOM_STATE_INFO_VERSION */
    uint32_t name_id;
    uint32_t runtime_param_count;    /* parameters this state expects to change often */
    char name[64];
} ages_custom_state_info;
#define AGES_CUSTOM_STATE_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_custom_state_info, 80);

/* A host image used as a texture parameter (M2). Mips tightly packed, largest first. */
typedef struct ages_custom_image_desc {
    uint32_t size; uint32_t version; /* AGES_CUSTOM_IMAGE_DESC_VERSION */
    uint32_t width; uint32_t height;
    uint32_t mip_count;
    int32_t format;                  /* AGES_CUSTOM_FORMAT_* */
    ages_cview pixels;               /* bytes */
} ages_custom_image_desc;
#define AGES_CUSTOM_IMAGE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_custom_image_desc, 48);

/* ---- instances and builds --------------------------------------------------------- */
typedef struct ages_custom_instance_desc {
    uint32_t size; uint32_t version; /* AGES_CUSTOM_INSTANCE_DESC_VERSION */
    ages_asset_id model;
    uint32_t state_index;
    uint32_t flags;                  /* 0 */
} ages_custom_instance_desc;
#define AGES_CUSTOM_INSTANCE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_custom_instance_desc, 24);

typedef struct ages_custom_build_desc {
    uint32_t size; uint32_t version; /* AGES_CUSTOM_BUILD_DESC_VERSION */
    uint32_t lod_first;              /* most detailed LOD to build */
    uint32_t lod_count;              /* 0 = every LOD from lod_first */
    uint32_t mips_to_skip;           /* drop the largest mips of every image */
    uint32_t flags;                  /* AGES_CUSTOM_BUILD_* */
} ages_custom_build_desc;
#define AGES_CUSTOM_BUILD_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_custom_build_desc, 24);

typedef struct ages_custom_build_status {
    uint32_t size; uint32_t version; /* set by the caller: AGES_CUSTOM_BUILD_STATUS_VERSION */
    int32_t state;                   /* AGES_CUSTOM_BUILD_RUNNING/DONE/FAILED */
    int32_t result;                  /* ages_result of a FAILED build */
    uint32_t ops_done;
    uint32_t ops_scheduled;          /* grows while the program is walked */
    uint64_t memory_bytes;           /* held by this build now */
    uint64_t time_ns;                /* total spent in build_step */
} ages_custom_build_status;
#define AGES_CUSTOM_BUILD_STATUS_VERSION 1u
AGES_ASSERT_SIZE(ages_custom_build_status, 40);

/* ---- results ------------------------------------------------------------------------
 * A finished build is: components -> LODs -> one mesh with surfaces (submeshes);
 * surfaces carry a host material reference and named values; images are shared
 * by the whole build and referenced by index. */
typedef struct ages_custom_build_info {
    uint32_t size; uint32_t version; /* set by the caller: AGES_CUSTOM_BUILD_INFO_VERSION */
    uint32_t component_count;
    uint32_t image_count;
    uint64_t memory_bytes;
} ages_custom_build_info;
#define AGES_CUSTOM_BUILD_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_custom_build_info, 24);

typedef struct ages_custom_component_info {
    uint32_t size; uint32_t version; /* set by the caller: AGES_CUSTOM_COMPONENT_INFO_VERSION */
    uint32_t name_id;
    uint32_t lod_count;              /* LODs present in this build, from lod_first */
    uint32_t bone_count;
    uint32_t _pad0;
} ages_custom_component_info;
#define AGES_CUSTOM_COMPONENT_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_custom_component_info, 24);

typedef struct ages_custom_bone {
    uint32_t name_id;
    int32_t parent;                  /* -1 for a root; parents precede children */
    ages_transform bind_local;       /* relative to the parent */
} ages_custom_bone;
AGES_ASSERT_SIZE(ages_custom_bone, 56);

typedef struct ages_custom_lod_info {
    uint32_t size; uint32_t version; /* set by the caller: AGES_CUSTOM_LOD_INFO_VERSION */
    uint32_t vertex_count;
    uint32_t index_count;
    uint32_t surface_count;
    uint32_t uv_count;
    uint32_t influences;             /* bone influences per vertex: 0, 4 or 8 */
    uint32_t attributes;             /* AGES_CUSTOM_MESH_* */
} ages_custom_lod_info;
#define AGES_CUSTOM_LOD_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_custom_lod_info, 32);

/* Caller-owned views sized from ages_custom_lod_info; a null view skips a stream. */
typedef struct ages_custom_mesh_out {
    uint32_t size; uint32_t version; /* AGES_CUSTOM_MESH_OUT_VERSION */
    ages_view positions;             /* ages_vec3 [vertex_count] */
    ages_view normals;               /* ages_vec3 */
    ages_view tangents;              /* float[4], w = bitangent sign */
    ages_view colors;                /* float[4] */
    ages_view uvs[AGES_CUSTOM_MAX_UVS]; /* float[2] */
    ages_view bone_indices;          /* uint16 [vertex_count * influences], into bones_copy */
    ages_view bone_weights;          /* float [vertex_count * influences], sum 1 */
    ages_view indices;               /* uint32 [index_count] */
} ages_custom_mesh_out;
#define AGES_CUSTOM_MESH_OUT_VERSION 1u
AGES_ASSERT_SIZE(ages_custom_mesh_out, 272);

typedef struct ages_custom_surface_info {
    uint32_t size; uint32_t version; /* set by the caller: AGES_CUSTOM_SURFACE_INFO_VERSION */
    uint32_t name_id;
    uint32_t value_count;
    uint64_t material_ref;           /* the host id given to the compiler */
    uint32_t first_index;
    uint32_t index_count;
} ages_custom_surface_info;
#define AGES_CUSTOM_SURFACE_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_custom_surface_info, 32);

typedef struct ages_custom_surface_value {
    uint32_t name_id;                /* material property */
    int32_t type;                    /* AGES_CUSTOM_VALUE_* */
    float f[4];                      /* SCALAR, COLOR */
    uint32_t image_index;            /* IMAGE */
    uint32_t _pad0;
} ages_custom_surface_value;
AGES_ASSERT_SIZE(ages_custom_surface_value, 32);

typedef struct ages_custom_image_info {
    uint32_t size; uint32_t version; /* set by the caller: AGES_CUSTOM_IMAGE_INFO_VERSION */
    uint32_t width; uint32_t height;
    uint32_t mip_count;
    int32_t format;                  /* AGES_CUSTOM_FORMAT_* */
    uint64_t byte_size;              /* all mips, tightly packed, largest first */
    uint64_t content_hash;           /* equal hash = equal pixels: reuse the texture */
} ages_custom_image_info;
#define AGES_CUSTOM_IMAGE_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_custom_image_info, 40);

/* ---- function table ------------------------------------------------------------ */
typedef struct ages_custom_api {
    uint32_t size; uint32_t version; /* sizeof(ages_custom_api), AGES_CUSTOM_API_MINOR */

    /* MAIN */
    ages_result (AGES_CALL *config_set)(ages_plugin_ctx* ctx, const ages_custom_config* config);

    /* MAIN: validate the whole blob (untrusted) and register it. `flags` is
     * AGES_ASSET_REG_*. Unregister fails with AGES_ERR_STATE while instances use it. */
    ages_result (AGES_CALL *model_register)(ages_plugin_ctx* ctx, ages_asset_id id, const void* blob, uint64_t size, uint32_t flags);
    ages_result (AGES_CALL *model_unregister)(ages_plugin_ctx* ctx, ages_asset_id id);
    /* READ */
    ages_result (AGES_CALL *model_info)(ages_plugin_ctx* ctx, ages_asset_id id, ages_custom_model_info* out);
    ages_result (AGES_CALL *param_info)(ages_plugin_ctx* ctx, ages_asset_id id, uint32_t param, ages_custom_param_info* out);
    ages_result (AGES_CALL *param_option)(ages_plugin_ctx* ctx, ages_asset_id id, uint32_t param, uint32_t option, ages_custom_option* out);
    ages_result (AGES_CALL *state_info)(ages_plugin_ctx* ctx, ages_asset_id id, uint32_t state, ages_custom_state_info* out);

    /* MAIN (M2; returns AGES_ERR_UNSUPPORTED before): pixels are copied. */
    ages_result (AGES_CALL *image_register)(ages_plugin_ctx* ctx, ages_asset_id id, const ages_custom_image_desc* desc);
    ages_result (AGES_CALL *image_unregister)(ages_plugin_ctx* ctx, ages_asset_id id);

    /* MAIN: values start at the model's defaults. */
    ages_result (AGES_CALL *instance_create)(ages_plugin_ctx* ctx, const ages_custom_instance_desc* desc, ages_custom_instance* out);
    ages_result (AGES_CALL *instance_destroy)(ages_plugin_ctx* ctx, ages_custom_instance instance);
    ages_result (AGES_CALL *instance_set_state)(ages_plugin_ctx* ctx, ages_custom_instance instance, uint32_t state);
    ages_result (AGES_CALL *instance_reset)(ages_plugin_ctx* ctx, ages_custom_instance instance);
    /* MAIN: value->type must match the parameter; scalars are not clamped. */
    ages_result (AGES_CALL *param_set)(ages_plugin_ctx* ctx, ages_custom_instance instance, uint32_t param, const ages_custom_value* value);
    ages_result (AGES_CALL *param_get)(ages_plugin_ctx* ctx, ages_custom_instance instance, uint32_t param, ages_custom_value* out);

    /* MAIN: snapshot the instance's values. */
    ages_result (AGES_CALL *build_create)(ages_plugin_ctx* ctx, ages_custom_instance instance,
                                          const ages_custom_build_desc* desc, ages_custom_build* out);
    /* OBJECT: run operations until `budget_ns` is spent (0 = until done). At least
     * one operation runs. Returns AGES_OK when done, AGES_CUSTOM_PENDING when work
     * remains, or an error (the build is then FAILED). `cancel` is optional: any
     * thread stores nonzero to stop. `status` is optional. */
    ages_result (AGES_CALL *build_step)(ages_plugin_ctx* ctx, ages_custom_build build, uint64_t budget_ns,
                                        const int32_t* cancel, ages_custom_build_status* status);
    /* MAIN */
    ages_result (AGES_CALL *build_release)(ages_plugin_ctx* ctx, ages_custom_build build);

    /* READ: valid once the build is DONE (AGES_ERR_STATE before). */
    ages_result (AGES_CALL *build_info)(ages_plugin_ctx* ctx, ages_custom_build build, ages_custom_build_info* out);
    ages_result (AGES_CALL *component_info)(ages_plugin_ctx* ctx, ages_custom_build build, uint32_t component,
                                            ages_custom_component_info* out);
    ages_result (AGES_CALL *bones_copy)(ages_plugin_ctx* ctx, ages_custom_build build, uint32_t component,
                                        const ages_view* out_bones);
    ages_result (AGES_CALL *lod_info)(ages_plugin_ctx* ctx, ages_custom_build build, uint32_t component, uint32_t lod,
                                      ages_custom_lod_info* out);
    ages_result (AGES_CALL *mesh_copy)(ages_plugin_ctx* ctx, ages_custom_build build, uint32_t component, uint32_t lod,
                                       const ages_custom_mesh_out* out);
    ages_result (AGES_CALL *surface_info)(ages_plugin_ctx* ctx, ages_custom_build build, uint32_t component, uint32_t lod,
                                          uint32_t surface, ages_custom_surface_info* out);
    ages_result (AGES_CALL *surface_values_copy)(ages_plugin_ctx* ctx, ages_custom_build build, uint32_t component,
                                                 uint32_t lod, uint32_t surface, const ages_view* out_values);
    ages_result (AGES_CALL *image_info)(ages_plugin_ctx* ctx, ages_custom_build build, uint32_t image,
                                        ages_custom_image_info* out);
    ages_result (AGES_CALL *image_copy)(ages_plugin_ctx* ctx, ages_custom_build build, uint32_t image,
                                        const ages_buffer* out);
} ages_custom_api;
AGES_ASSERT_SIZE(ages_custom_api, 8 + 27 * 8);

AGES_END_C

#endif /* AGES_CUSTOM_H */
