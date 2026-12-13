/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_facerig.h - ages_facerig: face rig evaluation.
 *
 * Lead-owned contract (docs/systems/facerig/DESIGN.md). Append-only within API
 * major 1. Our own code (not derived from Unreal Engine source).
 *
 * What it does: control values in; joint deltas, blend shape weights and
 * material-map weights out. A rig comes from flat arrays (rig_cook) or from a
 * binary .dna file (dna_cook, file versions 2.1 to 2.8), whose meshes can be
 * read too (dna_mesh_info, dna_mesh_read). Rigs of one topology blend into a
 * new rig (rig_blend).
 *
 * Function markings (docs/ARCHITECTURE.md section 4):
 *   MAIN  - one thread at a time per context (the host's main/game thread).
 *   READ  - any thread, concurrently with other READ and RANGE calls, never
 *           concurrently with MAIN calls that change the same objects.
 *   RANGE - job-safe batch over [begin, end); disjoint ranges may run at once;
 *           never calls back into the host except mem_alloc(AGES_MEM_TEMP)/
 *           mem_free and the optional profile hooks.
 *   ANY   - pure function of its arguments; any thread.
 * All pointers are borrowed for the duration of the call.
 *
 * Every function validates its inputs. A bad handle, size, index or NaN returns
 * an error (or sets the item's result); it never crashes.
 */
#ifndef AGES_FACERIG_H
#define AGES_FACERIG_H

#include "ages/ages_anim_types.h"

AGES_BEGIN_C

#define AGES_FACERIG_SYSTEM_NAME  "facerig"
#define AGES_FACERIG_API_MAJOR    1u
#define AGES_FACERIG_API_MINOR    1u
#define AGES_FACERIG_STATE_SCHEMA 1u
#define AGES_FACERIG_BLOB_VERSION 1u
#define AGES_ASSET_FACERIG        AGES_FOURCC('A','F','R','G')

/* State chunks (ages_plugin.h state blob), both REQUIRED. */
#define AGES_FACERIG_CHUNK_INSTANCES AGES_FOURCC('F','R','I','N')
#define AGES_FACERIG_CHUNK_POOL      AGES_FOURCC('F','R','P','L')

#define AGES_FACERIG_MAX_ITEMS         65535u        /* controls, joints, shapes, maps */
#define AGES_FACERIG_MAX_LODS          32u
#define AGES_FACERIG_MAX_ASSETS        256u
#define AGES_FACERIG_MAX_INSTANCES     4096u
#define AGES_FACERIG_MAX_BLOB_BYTES    (64u << 20)
#define AGES_FACERIG_JOINT_ATTRS       9u            /* tx ty tz, rx ry rz, sx sy sz */
#define AGES_FACERIG_NAME_CAPACITY     64u

AGES_DEFINE_HANDLE(ages_facerig_instance);

/* Item kinds, for names and LOD lists. */
#define AGES_FACERIG_KIND_GUI_CONTROL 0
#define AGES_FACERIG_KIND_RAW_CONTROL 1
#define AGES_FACERIG_KIND_JOINT       2
#define AGES_FACERIG_KIND_BLEND_SHAPE 3
#define AGES_FACERIG_KIND_ANIM_MAP    4
#define AGES_FACERIG_KIND_MESH        5   /* names only */
#define AGES_FACERIG_KIND_COUNT       6

/* Value stages (instance_get_values). The input buffer is
 * raw | corrective | network | pose-driven, in that order. */
#define AGES_FACERIG_STAGE_GUI          0
#define AGES_FACERIG_STAGE_RAW          1
#define AGES_FACERIG_STAGE_CORRECTIVE   2
#define AGES_FACERIG_STAGE_NETWORK      3
#define AGES_FACERIG_STAGE_POSE         4
#define AGES_FACERIG_STAGE_NETWORK_MASK 5

/* ages_facerig_rig_info.flags */
#define AGES_FACERIG_RIG_HOST_SPACE              1u     /* authored in the host's space and units */
#define AGES_FACERIG_RIG_HAS_POSE_DRIVERS        2u
#define AGES_FACERIG_RIG_HAS_TWIST_SWING         4u
#define AGES_FACERIG_RIG_HAS_NETWORKS            8u
/* Data present in the file that this build does not evaluate. */
#define AGES_FACERIG_RIG_UNSUPPORTED_POSE_DRIVERS  0x100u
#define AGES_FACERIG_RIG_UNSUPPORTED_TWIST_SWING   0x200u
#define AGES_FACERIG_RIG_UNSUPPORTED_NETWORKS      0x400u
#define AGES_FACERIG_RIG_UNSUPPORTED_QUAT_JOINTS   0x800u

/* Axis directions of the source data (ages_facerig_rig_info.axis_*). */
#define AGES_FACERIG_DIR_LEFT  0
#define AGES_FACERIG_DIR_RIGHT 1
#define AGES_FACERIG_DIR_UP    2
#define AGES_FACERIG_DIR_DOWN  3
#define AGES_FACERIG_DIR_FRONT 4
#define AGES_FACERIG_DIR_BACK  5

/* ---- authored rig input (rig_cook) ------------------------------------------ *
 * All values are in the host's space and units. Rotation outputs are Euler
 * angles in radians: q = qz * qy * qx, where qa = (axis_a * sin(a/2), cos(a/2)). */

/* One piece of a piecewise-linear table: if from <= in[input] <= to, add
 * slope * in[input] + cut to out[output]. Rows are tested in order; after a hit,
 * later consecutive rows with the same (input, output) are skipped. Outputs are
 * clamped to [0, 1]. */
typedef struct ages_facerig_map_row {
    uint16_t input;
    uint16_t output;
    float    from;
    float    to;
    float    slope;
    float    cut;
} ages_facerig_map_row;
AGES_ASSERT_SIZE(ages_facerig_map_row, 20);

/* One factor of a corrective. Corrective c = min(1, prod(weight_t) *
 * prod(clamp01(in[input_t]))) over its terms; it is written to input-buffer index
 * raw_count + c. `input` is an input-buffer index that is not itself a corrective. */
typedef struct ages_facerig_corrective_term {
    uint16_t corrective;
    uint16_t input;
    float    weight;
} ages_facerig_corrective_term;
AGES_ASSERT_SIZE(ages_facerig_corrective_term, 8);

/* A sparse block of the joint matrix: out[output_indices[r]] =
 * sum over c of values[r * col_count + c] * in[input_indices[c]].
 * output index = joint * AGES_FACERIG_JOINT_ATTRS + attribute. Rows are ordered
 * so that LOD l uses the first lod_row_counts[l] of them. Each output index
 * appears in at most one row of one group. */
typedef struct ages_facerig_joint_group {
    uint32_t row_count;
    uint32_t col_count;
    const uint16_t* lod_row_counts;   /* [lod_count], non-increasing */
    const uint16_t* input_indices;    /* [col_count] */
    const uint16_t* output_indices;   /* [row_count] */
    const float*    values;           /* [row_count * col_count], row-major */
} ages_facerig_joint_group;
AGES_ASSERT_SIZE(ages_facerig_joint_group, 40);

typedef struct ages_facerig_blend_binding {
    uint16_t input;                   /* input-buffer index */
    uint16_t channel;                 /* blend shape channel */
} ages_facerig_blend_binding;
AGES_ASSERT_SIZE(ages_facerig_blend_binding, 4);

/* ---- pose drivers ----------------------------------------------------------- *
 * A solver compares a few input-buffer values with one target per pose and
 * turns the distances into pose weights; each pose then adds weight times its
 * output weights into pose controls. Pose controls are the input-buffer indices
 * from raw_count + corrective_count, so joint rows, correctives' inputs aside,
 * blend bindings and map rows can read them. Solvers run in order; each zeroes
 * the controls its poses write before adding. */
#define AGES_FACERIG_POSE_ADDITIVE       0
#define AGES_FACERIG_POSE_INTERPOLATIVE  1
/* Distance methods. All but EUCLIDEAN read inputs in groups of four: x y z w. */
#define AGES_FACERIG_DISTANCE_EUCLIDEAN  0
#define AGES_FACERIG_DISTANCE_QUATERNION 1
#define AGES_FACERIG_DISTANCE_SWING      2
#define AGES_FACERIG_DISTANCE_TWIST      3
#define AGES_FACERIG_KERNEL_GAUSSIAN     0
#define AGES_FACERIG_KERNEL_EXPONENTIAL  1
#define AGES_FACERIG_KERNEL_LINEAR       2
#define AGES_FACERIG_KERNEL_CUBIC        3
#define AGES_FACERIG_KERNEL_QUINTIC      4
#define AGES_FACERIG_NORMALIZE_ABOVE_ONE 0
#define AGES_FACERIG_NORMALIZE_ALWAYS    1

#define AGES_FACERIG_MAX_POSE_SOLVERS  256u
#define AGES_FACERIG_MAX_SOLVER_POSES  256u  /* poses, and inputs, of one solver */
#define AGES_FACERIG_MAX_DRIVER_POSES  4096u

typedef struct ages_facerig_pose_solver {
    uint32_t        input_count;
    uint32_t        pose_count;
    const uint16_t* inputs;       /* [input_count] input-buffer indices, not correctives */
    const uint16_t* poses;        /* [pose_count] indices into the description's poses */
    const float*    targets;      /* [pose_count * input_count], one row per pose */
    uint8_t         solver_type;      /* AGES_FACERIG_POSE_* */
    uint8_t         distance_method;  /* AGES_FACERIG_DISTANCE_* */
    uint8_t         weight_function;  /* AGES_FACERIG_KERNEL_* */
    uint8_t         normalize_method; /* AGES_FACERIG_NORMALIZE_* */
    uint8_t         twist_axis;       /* 0 X, 1 Y, 2 Z; swing and twist distances */
    uint8_t         automatic_radius; /* 1 = mean distance between targets */
    uint16_t        _pad0;
    float           radius;           /* kernel width; radians for angular distances */
    float           weight_threshold; /* weights at or below it become 0 */
} ages_facerig_pose_solver;
AGES_ASSERT_SIZE(ages_facerig_pose_solver, 48);

typedef struct ages_facerig_pose {
    float           scale;        /* multiplies the pose's weight after normalising */
    uint32_t        input_count;  /* controls that multiply the weight; may be 0 */
    uint32_t        output_count;
    uint32_t        _pad0;
    const uint16_t* inputs;       /* [input_count] input-buffer indices, not correctives */
    const uint16_t* outputs;      /* [output_count] pose controls (input-buffer indices) */
    const float*    weights;      /* [output_count] */
} ages_facerig_pose;
AGES_ASSERT_SIZE(ages_facerig_pose, 40);

typedef struct ages_facerig_rig_desc {
    uint32_t size; uint32_t version;      /* AGES_FACERIG_RIG_DESC_VERSION */
    uint32_t flags;                       /* reserved, 0 */
    uint32_t lod_count;                   /* 1..AGES_FACERIG_MAX_LODS; 0 is the most detailed */
    uint32_t joint_count;
    uint32_t gui_count;
    uint32_t raw_count;                   /* >= 1 */
    uint32_t corrective_count;
    uint32_t blend_shape_count;
    uint32_t anim_map_count;
    uint32_t gui_row_count;
    uint32_t corrective_term_count;
    uint32_t joint_group_count;
    uint32_t blend_binding_count;
    uint32_t map_row_count;
    uint32_t _pad0;
    const int32_t*       joint_parents;   /* [joint_count]; parents[i] < i; -1 = root */
    const ages_transform* joint_neutral;  /* [joint_count], parent-relative; scale usually 1 */
    const char**         gui_names;       /* [gui_count] UTF-8, unique per kind */
    const char**         raw_names;       /* [raw_count] */
    const char**         joint_names;     /* [joint_count] */
    const char**         blend_shape_names; /* [blend_shape_count] */
    const char**         anim_map_names;  /* [anim_map_count] */
    const ages_facerig_map_row* gui_rows; /* [gui_row_count] gui -> raw */
    const ages_facerig_corrective_term* corrective_terms; /* [corrective_term_count] */
    const ages_facerig_joint_group* joint_groups;         /* [joint_group_count] */
    const ages_facerig_blend_binding* blend_bindings;     /* [blend_binding_count] */
    const uint32_t* lod_blend_binding_counts;             /* [lod_count] leading entries used */
    const ages_facerig_map_row* map_rows;                 /* [map_row_count] input buffer -> map */
    const uint32_t* lod_map_row_counts;                   /* [lod_count] leading rows used */
    uint32_t pose_control_count;  /* inputs the poses write */
    uint32_t pose_solver_count;
    uint32_t driver_pose_count;
    uint32_t _pad1;
    const ages_facerig_pose_solver* pose_solvers;  /* [pose_solver_count] */
    const ages_facerig_pose*        poses;         /* [driver_pose_count] */
    const uint32_t* lod_pose_solver_counts;        /* [lod_count] leading solvers run */
    /* [raw_count] starting values, or null for zeros. A quaternion's w starts
     * at 1. A control with a non-zero value must not be written by a gui row. */
    const float*    raw_defaults;
} ages_facerig_rig_desc;
#define AGES_FACERIG_RIG_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_facerig_rig_desc, 224);

/* ---- .dna import (dna_cook) ------------------------------------------------- */
#define AGES_FACERIG_DNA_SKIP_JOINTS       1u
#define AGES_FACERIG_DNA_SKIP_BLEND_SHAPES 2u
#define AGES_FACERIG_DNA_SKIP_ANIM_MAPS    4u

typedef struct ages_facerig_dna_options {
    uint32_t size; uint32_t version;      /* AGES_FACERIG_DNA_OPTIONS_VERSION */
    uint32_t first_lod;                   /* the file's LOD that becomes LOD 0 */
    uint32_t lod_limit;                   /* how many LODs to keep; 0 = all */
    uint32_t flags;                       /* AGES_FACERIG_DNA_SKIP_* */
    uint32_t _pad0;
} ages_facerig_dna_options;
#define AGES_FACERIG_DNA_OPTIONS_VERSION 1u
AGES_ASSERT_SIZE(ages_facerig_dna_options, 24);

/* ---- .dna geometry (dna_mesh_info, dna_mesh_read; API minor 1) -------------- *
 * One mesh of the file, in host space and units, laid out for a GPU: a vertex per
 * distinct (position, uv, normal) layout of the file; triangles fanned from each
 * face and wound so the cross product (b - a) x (c - a) points along the vertex
 * normals (front faces in Unity and in most hosts); the
 * AGES_FACERIG_DNA_MAX_INFLUENCES strongest joints per vertex, weights summing to
 * 1; blend shape targets sparse: per target its channel and the vertices it moves
 * with their position deltas. UVs are as stored (v up). */
#define AGES_FACERIG_DNA_MAX_INFLUENCES 4u

typedef struct ages_facerig_dna_mesh_info {
    uint32_t size; uint32_t version;      /* AGES_FACERIG_DNA_MESH_VERSION */
    uint32_t mesh_count;                  /* meshes in the file */
    uint32_t vertex_count;
    uint32_t triangle_count;
    uint32_t target_count;                /* blend shape targets */
    uint32_t delta_count;                 /* vertices moved, summed over targets */
    uint32_t lod;                         /* most detailed LOD that lists the mesh; AGES_FACERIG_MAX_LODS if none */
    uint32_t skinned;                     /* 1 when the file has skin weights for it */
    uint32_t joint_count;                 /* the file's joints, which bone indices index */
    char     name[64];                    /* NUL-terminated, truncated */
} ages_facerig_dna_mesh_info;
#define AGES_FACERIG_DNA_MESH_VERSION 1u
AGES_ASSERT_SIZE(ages_facerig_dna_mesh_info, 104);

/* Caller-owned arrays, each optional (null = not wanted). The counts must equal
 * dna_mesh_info's. */
typedef struct ages_facerig_dna_mesh {
    uint32_t size; uint32_t version;      /* AGES_FACERIG_DNA_MESH_VERSION */
    uint32_t vertex_count, triangle_count, target_count, delta_count;
    float*    positions;                  /* [vertex_count * 3] */
    float*    normals;                    /* [vertex_count * 3], unit length */
    float*    uvs;                        /* [vertex_count * 2] */
    uint32_t* triangles;                  /* [triangle_count * 3] vertex indices */
    uint16_t* bone_indices;               /* [vertex_count * 4] joint indices */
    float*    bone_weights;               /* [vertex_count * 4], strongest first */
    uint16_t* target_channels;            /* [target_count] blend shape channel */
    uint32_t* target_delta_counts;        /* [target_count]; targets' deltas are back to back */
    uint32_t* delta_vertices;             /* [delta_count] vertex indices */
    float*    deltas;                     /* [delta_count * 3] position deltas */
} ages_facerig_dna_mesh;
AGES_ASSERT_SIZE(ages_facerig_dna_mesh, 104);

/* ---- queries ---------------------------------------------------------------- */
typedef struct ages_facerig_rig_info {
    uint32_t size; uint32_t version;      /* AGES_FACERIG_RIG_INFO_VERSION */
    uint32_t blob_version;
    uint32_t flags;                       /* AGES_FACERIG_RIG_* */
    uint32_t lod_count;
    uint32_t joint_count;
    uint32_t gui_count;
    uint32_t raw_count;
    uint32_t corrective_count;
    uint32_t network_count;               /* network-driven inputs */
    uint32_t pose_count;                  /* pose-driven inputs */
    uint32_t blend_shape_count;
    uint32_t anim_map_count;
    uint32_t mesh_count;
    uint32_t network_mask_count;
    uint32_t ref_count;                   /* live instances; unregister fails while > 0 */
    uint64_t content_hash;
    uint64_t total_size;
    uint32_t source_file_version;         /* .dna: generation << 16 | version; 0 = authored */
    uint32_t translation_unit_cm;         /* 1 = source units are cm, 0 = metres or host units */
    int32_t  axis_x;                      /* AGES_FACERIG_DIR_* */
    int32_t  axis_y;
    int32_t  axis_z;
    uint32_t _pad0;
    char     name[64];                    /* NUL-terminated, truncated */
} ages_facerig_rig_info;
#define AGES_FACERIG_RIG_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_facerig_rig_info, 168);

/* ---- instances -------------------------------------------------------------- */
typedef struct ages_facerig_instance_desc {
    uint32_t size; uint32_t version;      /* AGES_FACERIG_INSTANCE_DESC_VERSION */
    ages_asset_id rig;                    /* a registered AGES_ASSET_FACERIG */
    uint32_t lod;
    uint32_t flags;                       /* reserved, 0 */
    uint64_t user_data;
} ages_facerig_instance_desc;
#define AGES_FACERIG_INSTANCE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_facerig_instance_desc, 32);

/* ---- per-frame batch -------------------------------------------------------- */
#define AGES_FACERIG_FRAME_INPUT_GUI       1u  /* control_values are GUI controls */
#define AGES_FACERIG_FRAME_INPUT_RAW       2u  /* control_values are raw controls */
#define AGES_FACERIG_FRAME_OUTPUT_COMPOSED 4u  /* joints = neutral composed with delta */

/* One frame of work for evaluate_range. Item i = instances[i]. All arrays are
 * caller-owned and read or written only at item i's offsets (in elements).
 *
 * Input: with INPUT_GUI or INPUT_RAW (not both), gui_count or raw_count floats at
 * control_offsets[i] replace the instance's stored values. With neither, the
 * stored values are used (GUI or raw, whichever was written last).
 *
 * Joint output (joint_count transforms), in host space and units:
 *   delta (default): pos = translation delta, rot = rotation delta,
 *                    scale = additive scale delta (0 = unchanged);
 *   composed:        pos = neutral.pos + delta, rot = neutral.rot * delta,
 *                    scale = neutral.scale + delta.
 * Joints, blend shape channels and maps outside the instance's LOD get a zero
 * delta (or the neutral) and weight 0, so no slice is left stale. */
typedef struct ages_facerig_frame {
    uint32_t size; uint32_t version;      /* AGES_FACERIG_FRAME_VERSION */
    uint32_t instance_count;
    uint32_t flags;                       /* AGES_FACERIG_FRAME_* */
    const ages_facerig_instance* instances; /* [instance_count] */
    const float*    control_values;       /* or null */
    const uint32_t* control_offsets;      /* [instance_count] or null */
    ages_transform* joints;               /* or null */
    const uint32_t* joint_offsets;
    float*          blend_weights;        /* 0..1, or null */
    const uint32_t* blend_offsets;
    float*          map_weights;          /* 0..1, or null */
    const uint32_t* map_offsets;
    int32_t*        results;              /* [instance_count] ages_result, or null */
} ages_facerig_frame;
#define AGES_FACERIG_FRAME_VERSION 1u
AGES_ASSERT_SIZE(ages_facerig_frame, 96);

/* ---- the function table (ages_plugin_desc.api) ------------------------------ */
typedef struct ages_facerig_api {
    uint32_t size; uint32_t version;      /* version = AGES_FACERIG_API_MINOR */

    /* -- cooking (ANY; the blob is streamed to `out`) -- */
    ages_result (AGES_CALL *rig_cook)(ages_plugin_ctx* ctx, const ages_facerig_rig_desc* desc,
                                      const ages_writer* out);
    /* A binary .dna file (2.1 to 2.8): definition, behaviour (GUI table,
     * correctives, joint matrices, blend shape channels, animated maps, LODs)
     * and the RBF pose drivers. Layers this build does not evaluate (twist and
     * swing, neural networks, quaternion joints) set AGES_FACERIG_RIG_UNSUPPORTED_*.
     * AGES_ERR_VERSION for another file version, AGES_ERR_UNSUPPORTED for a file
     * without a coordinate system or with children before parents,
     * AGES_ERR_CORRUPT_DATA for a damaged file. `options` may be null. */
    ages_result (AGES_CALL *dna_cook)(ages_plugin_ctx* ctx, const void* bytes, uint64_t byte_count,
                                      const ages_facerig_dna_options* options,
                                      const ages_writer* out);

    /* -- assets (MAIN) -- */
    /* flags: AGES_ASSET_REG_*. Validates the whole blob and builds the
     * conversion into the context's ages_space. */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, ages_asset_id id,
                                            const void* blob, uint64_t blob_size, uint32_t flags);
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, ages_asset_id id);

    /* -- queries (READ) -- */
    ages_result (AGES_CALL *rig_info)(ages_plugin_ctx* ctx, ages_asset_id id,
                                      ages_facerig_rig_info* out);
    /* UTF-8, NUL-terminated; AGES_ERR_BUFFER_TOO_SMALL if capacity is short. */
    ages_result (AGES_CALL *rig_name)(ages_plugin_ctx* ctx, ages_asset_id id, int32_t kind,
                                      uint32_t index, char* buf, uint32_t capacity);
    /* All ages_name_id() values of one kind, in index order. */
    ages_result (AGES_CALL *rig_name_ids)(ages_plugin_ctx* ctx, ages_asset_id id, int32_t kind,
                                          uint32_t* out, uint32_t capacity, uint32_t* out_count);
    ages_result (AGES_CALL *rig_joint_parents)(ages_plugin_ctx* ctx, ages_asset_id id,
                                               int32_t* out, uint32_t capacity);
    /* Neutral local transforms, converted to host space and units. */
    ages_result (AGES_CALL *rig_joint_neutral)(ages_plugin_ctx* ctx, ages_asset_id id,
                                               ages_transform* out, uint32_t capacity);
    /* Item indices active at `lod`; kind = joint, blend shape or anim map. */
    ages_result (AGES_CALL *rig_lod_indices)(ages_plugin_ctx* ctx, ages_asset_id id, int32_t kind,
                                             uint32_t lod, uint16_t* out, uint32_t capacity,
                                             uint32_t* out_count);

    /* -- instances (MAIN) -- */
    ages_result (AGES_CALL *instance_create)(ages_plugin_ctx* ctx,
                                             const ages_facerig_instance_desc* desc,
                                             ages_facerig_instance* out);
    ages_result (AGES_CALL *instance_destroy)(ages_plugin_ctx* ctx, ages_facerig_instance instance);
    ages_result (AGES_CALL *instance_set_lod)(ages_plugin_ctx* ctx, ages_facerig_instance instance,
                                              uint32_t lod);
    /* kind = GUI or raw control. indices null = controls 0..count-1. */
    ages_result (AGES_CALL *instance_set_controls)(ages_plugin_ctx* ctx,
                                                   ages_facerig_instance instance, int32_t kind,
                                                   const uint16_t* indices, const float* values,
                                                   uint32_t count);
    /* Per-region blend of the rig's networks, 0..1 (default 1). */
    ages_result (AGES_CALL *instance_set_network_mask)(ages_plugin_ctx* ctx,
                                                       ages_facerig_instance instance,
                                                       const float* values, uint32_t count);

    /* -- readback (READ) -- */
    ages_result (AGES_CALL *instance_get_values)(ages_plugin_ctx* ctx,
                                                 ages_facerig_instance instance, int32_t stage,
                                                 float* out, uint32_t capacity,
                                                 uint32_t* out_count);
    /* GUI values that would produce the instance's current raw values. */
    ages_result (AGES_CALL *raw_to_gui)(ages_plugin_ctx* ctx, ages_facerig_instance instance,
                                        float* out, uint32_t capacity, uint32_t* out_count);

    /* -- frame (RANGE) -- */
    /* Instances in one frame must be distinct. */
    void (AGES_CALL *evaluate_range)(ages_plugin_ctx* ctx, const ages_facerig_frame* frame,
                                     uint32_t begin, uint32_t end, uint32_t worker_index);

    /* ---- API minor 1 ---- */
    /* -- .dna geometry (ANY) -- */
    ages_result (AGES_CALL *dna_mesh_info)(ages_plugin_ctx* ctx, const void* bytes, uint64_t byte_count,
                                           uint32_t mesh, ages_facerig_dna_mesh_info* out);
    ages_result (AGES_CALL *dna_mesh_read)(ages_plugin_ctx* ctx, const void* bytes, uint64_t byte_count,
                                           uint32_t mesh, ages_facerig_dna_mesh* out);
    /* -- blending (READ; the blob is streamed to `out`) -- */
    /* A new rig from registered rigs of one topology (heads made from one
     * archetype): same counts, names, matrix layout and LOD lists. Neutral joint
     * transforms (rotations normalised and sign-aligned), joint matrix values,
     * corrective weights, table values and pose targets are weighted averages;
     * all else is the first rig's. Weights are >= 0 and normalised (sum > 0).
     * AGES_ERR_INVALID_ARG when the topologies differ. */
    ages_result (AGES_CALL *rig_blend)(ages_plugin_ctx* ctx, const ages_asset_id* rigs, const float* weights,
                                       uint32_t count, const ages_writer* out);
} ages_facerig_api;
AGES_ASSERT_SIZE(ages_facerig_api, 8 + 8 * 21);

AGES_END_C

#endif /* AGES_FACERIG_H */
