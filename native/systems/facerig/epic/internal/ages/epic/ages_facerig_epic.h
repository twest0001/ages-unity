// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/RigLogic/Source/RigLogicLib/Private/riglogic/ and Private/dna/ (data layouts)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Lead-owned internal contract of ages_facerig (docs/systems/facerig/DESIGN.md).
// Not part of the ABI and not bound to C#. Compiles as C11 and C++17.
//
// Evaluators are pure: no allocation, no globals, no locks. Arrays are sized by
// the counts in ages_facerig_epic_rig. Inputs are already validated (the blob is
// checked once at asset_register), so evaluators do not re-check indices.

#ifndef AGES_FACERIG_EPIC_H
#define AGES_FACERIG_EPIC_H

#include "ages/ages_facerig.h"

AGES_BEGIN_C

/* ---- compiled rig: a view into a registered blob ---------------------------- */
typedef struct ages_facerig_epic_corrective {
    uint32_t term_offset;   /* into corrective_inputs */
    uint32_t term_count;    /* 0 = the corrective stays 0 */
    float    weight;        /* product of the term weights */
    uint32_t _pad0;
} ages_facerig_epic_corrective;

/* The joint matrix block of one group, stored for 4-wide evaluation: rows are
 * padded to a multiple of 4; values are blocks of 4 rows, column-major inside a
 * block: values[block * col_count * 4 + col * 4 + lane]. */
typedef struct ages_facerig_epic_joint_group {
    uint32_t row_count;
    uint32_t col_count;
    uint32_t padded_row_count;
    uint32_t _pad0;
    const uint16_t* lod_row_counts;  /* [lod_count] */
    const uint16_t* input_indices;   /* [col_count] */
    const uint16_t* output_indices;  /* [row_count], joint * 9 + attribute */
    const float*    values;          /* [padded_row_count * col_count] */
} ages_facerig_epic_joint_group;

typedef struct ages_facerig_epic_rig {
    uint32_t lod_count, joint_count, gui_count, raw_count;
    uint32_t corrective_count, network_count, pose_count, input_count; /* input_count = raw + corrective + network + pose */
    uint32_t blend_shape_count, anim_map_count, gui_row_count, map_row_count;
    uint32_t joint_group_count, blend_binding_count, network_mask_count, _pad0;
    const ages_facerig_map_row* gui_rows;
    const ages_facerig_epic_corrective* correctives;      /* [corrective_count] */
    const uint16_t* corrective_inputs;
    const ages_facerig_epic_joint_group* joint_groups;    /* [joint_group_count] */
    const ages_facerig_blend_binding* blend_bindings;
    const uint32_t* lod_blend_binding_counts;
    const ages_facerig_map_row* map_rows;
    const uint32_t* lod_map_row_counts;
    /* Optional later stages (null when the rig has none). */
    const void* pose_drivers;  /* ages_facerig_epic_pose_data */
    const void* twist_swing;   /* ages_facerig_epic_twist_swing_data */
    const void* networks;
} ages_facerig_epic_rig;

/* One twist and/or swing setup. A quaternion input is four input indices
 * (x, y, z, w). A setup carries both halves when they read the same joint. */
typedef struct ages_facerig_epic_twist_setup {
    int32_t         twist_axis, swing_axis;   /* 0 X, 1 Y, 2 Z */
    uint32_t        twist_count, swing_count; /* output joints; 0 = that half is absent */
    const uint16_t* twist_inputs;             /* [4], null when absent */
    const uint16_t* swing_inputs;             /* [4], null when absent */
    const float*    twist_weights;            /* [twist_count] */
    const float*    swing_weights;            /* [swing_count] */
    const uint16_t* twist_joints;             /* [twist_count] */
    const uint16_t* swing_joints;             /* [swing_count] */
} ages_facerig_epic_twist_setup;

typedef struct ages_facerig_epic_twist_swing_data {
    uint32_t setup_count;
    int32_t  angle_unit_radians; /* 1 = radians, 0 = degrees */
    int32_t  sequence;           /* AGES_FACERIG_EPIC_SEQ_* */
    int32_t  sign[3];            /* +1 or -1 per axis */
    const ages_facerig_epic_twist_setup* setups;
} ages_facerig_epic_twist_swing_data;

/* Pose drivers. Records are stored in the blob as they are; offsets index the
 * shared arrays of ages_facerig_epic_pose_data. */
typedef struct ages_facerig_epic_solver {
    uint32_t input_count, pose_count;
    uint32_t input_offset;        /* into indices */
    uint32_t pose_offset;         /* into solver_poses */
    uint32_t target_offset;       /* into floats: [pose_count * input_count], converted */
    uint32_t coefficient_offset;  /* into floats: [pose_count^2], interpolative only */
    uint32_t solver_type, distance_method, weight_function, normalize_method, twist_axis;
    float    radius, weight_threshold;
    uint32_t _pad0;
} ages_facerig_epic_solver;

typedef struct ages_facerig_epic_pose {
    float    scale;
    uint32_t input_offset, input_count;    /* into indices */
    uint32_t output_offset, output_count;  /* into outputs and weights */
} ages_facerig_epic_pose;

typedef struct ages_facerig_epic_pose_data {
    uint32_t solver_count, pose_count;
    const ages_facerig_epic_solver* solvers;
    const ages_facerig_epic_pose*   poses;
    const uint32_t* lod_solver_counts;
    const uint16_t* indices;       /* solver inputs and pose multipliers */
    const uint16_t* solver_poses;
    const uint16_t* outputs;
    const float*    weights;
    const float*    floats;        /* targets and coefficients */
} ages_facerig_epic_pose_data;

/* Cook time: converts `targets` for the distance method, resolves an automatic
 * radius into solver->radius and, for an interpolative solver, writes the
 * inverted kernel matrix. `coefficients` and `work` hold pose_count^2 floats
 * (work: 2 * pose_count more), `permute` pose_count entries. */
void ages_facerig_epic_rbf_prepare(ages_facerig_epic_solver* solver, int32_t automatic_radius,
                                   float* targets, float* coefficients, float* work, uint32_t* permute);

/* ---- evaluators (Track A) --------------------------------------------------- */
/* Forward piecewise-linear table. Zeroes out[0..out_count) first, clamps to [0,1]. */
void ages_facerig_epic_map_forward(const ages_facerig_map_row* rows, uint32_t row_count,
                                   const float* in, float* out, uint32_t out_count);
/* Best-effort inverse: finds `in` values that reproduce `out`. Zeroes in[0..in_count) first. */
void ages_facerig_epic_map_reverse(const ages_facerig_map_row* rows, uint32_t row_count,
                                   const float* out, float* in, uint32_t in_count);
/* inputs[raw_count + c] = corrective c. */
void ages_facerig_epic_correctives(const ages_facerig_epic_rig* rig, float* inputs);

/* Size in floats of the blocked storage, and the conversion from row-major. */
uint64_t ages_facerig_epic_block_value_count(uint32_t row_count, uint32_t col_count);
void ages_facerig_epic_block_values(const float* row_major, uint32_t row_count, uint32_t col_count,
                                    float* out_blocks);
/* attrs [joint_count * 9] must be zero on entry; rows beyond the LOD stay zero.
 * Values are in the source's axes, units and rotation unit. */
void ages_facerig_epic_joints(const ages_facerig_epic_rig* rig, uint32_t lod, const float* inputs,
                              float* attrs);
/* weights [blend_shape_count] / [anim_map_count]; zeroed by the callee. */
void ages_facerig_epic_blend_shapes(const ages_facerig_epic_rig* rig, uint32_t lod,
                                    const float* inputs, float* weights);
void ages_facerig_epic_anim_maps(const ages_facerig_epic_rig* rig, uint32_t lod,
                                 const float* inputs, float* weights);

/* ---- rotations and spaces (Track A) ----------------------------------------- */
#define AGES_FACERIG_EPIC_SEQ_XYZ 0   /* values match the .dna encoding */
#define AGES_FACERIG_EPIC_SEQ_XZY 1
#define AGES_FACERIG_EPIC_SEQ_YXZ 2
#define AGES_FACERIG_EPIC_SEQ_YZX 3
#define AGES_FACERIG_EPIC_SEQ_ZXY 4
#define AGES_FACERIG_EPIC_SEQ_ZYX 5

typedef struct ages_facerig_epic_basis {
    float   m[9];          /* column-major: source axes expressed in host space */
    float   det;           /* +1 or -1 */
    float   unit_scale;    /* source length unit -> host units */
    float   angle_scale;   /* source angle unit -> radians */
    int32_t sequence;      /* AGES_FACERIG_EPIC_SEQ_* */
    int32_t sign[3];       /* +1 or -1 per axis */
} ages_facerig_epic_basis;

/* axis_* = AGES_FACERIG_DIR_*. `space` null gives the identity basis (authored rigs:
 * the other arguments are ignored). */
ages_result ages_facerig_epic_basis_init(const ages_space* space, int32_t axis_x, int32_t axis_y,
                                         int32_t axis_z, int32_t translation_unit_cm,
                                         int32_t angle_unit_radians, int32_t sequence,
                                         const int32_t sign[3], ages_facerig_epic_basis* out);
/* Euler angles in radians, in the source frame. */
ages_quat ages_facerig_epic_euler_to_quat(float x, float y, float z, int32_t sequence,
                                          const int32_t sign[3]);
/* One joint's 9 attributes -> delta transform in host space. */
void ages_facerig_epic_joint_delta(const ages_facerig_epic_basis* basis, const float attrs[9],
                                   ages_transform* out);
/* Source-space neutral transform -> host space. */
void ages_facerig_epic_neutral(const ages_facerig_epic_basis* basis, const ages_transform* source,
                               ages_transform* out);
/* pos = n.pos + d.pos, rot = n.rot * d.rot, scale = n.scale + d.scale. out may alias d. */
void ages_facerig_epic_compose(const ages_transform* neutral, const ages_transform* delta,
                               ages_transform* out);

/* ---- later stages (Track B; Track A keeps no-op stubs in src/stub_*.cpp) -- */
uint32_t ages_facerig_epic_ext_scratch_floats(const ages_facerig_epic_rig* rig);
void ages_facerig_epic_networks(const ages_facerig_epic_rig* rig, uint32_t lod, const float* mask,
                                float* inputs, float* scratch);
void ages_facerig_epic_pose_drivers(const ages_facerig_epic_rig* rig, uint32_t lod, float* inputs,
                                    float* scratch);
void ages_facerig_epic_twist_swing(const ages_facerig_epic_rig* rig, uint32_t lod,
                                   const float* inputs, float* attrs);

/* ---- .dna reader (epic/dna_reader.cpp, epic/dna_geometry.cpp) ---------------- *
 * Produces the same description rig_cook takes (joint rows and neutrals in the
 * file's axes and units), plus what only a file carries. Track A's blob writer
 * consumes it. Everything pointed to lives in `arena`, freed by dna_free. */
typedef struct ages_facerig_epic_source {
    int32_t  axis_x, axis_y, axis_z;      /* AGES_FACERIG_DIR_* */
    int32_t  translation_unit_cm;         /* 1 = cm, 0 = m */
    int32_t  angle_unit_radians;          /* 1 = radians, 0 = degrees */
    int32_t  sequence;                    /* AGES_FACERIG_EPIC_SEQ_*; XYZ before file 2.7 */
    int32_t  sign[3];
    uint32_t file_version;                /* generation << 16 | version */
    uint32_t rig_flags;                   /* AGES_FACERIG_RIG_UNSUPPORTED_* and HAS_* */
    uint32_t network_mask_count;
    const uint32_t* lod_joint_counts;     /* [lod_count] */
    const uint16_t* lod_joint_indices;    /* concatenated, LOD 0 first */
    const char*  name;
    const char** mesh_names;              /* [mesh_count] */
    uint32_t mesh_count;
    uint32_t _pad0;
} ages_facerig_epic_source;

typedef struct ages_facerig_epic_parsed {
    ages_facerig_rig_desc desc;
    ages_facerig_epic_source source;
    void*    arena;
    uint64_t arena_size;
} ages_facerig_epic_parsed;

/* `options` may be null. The input is untrusted: every count and offset is
 * checked against byte_count before use. On failure `out` holds nothing to free. */
ages_result ages_facerig_epic_dna_parse(const ages_host_api* host, const void* bytes,
                                        uint64_t byte_count,
                                        const ages_facerig_dna_options* options,
                                        ages_facerig_epic_parsed* out);
void ages_facerig_epic_dna_free(const ages_host_api* host, ages_facerig_epic_parsed* parsed);

/* One mesh of the geometry layer, converted into host->space (public header,
 * dna_mesh_info / dna_mesh_read). Untrusted input, as above. */
ages_result ages_facerig_epic_dna_mesh_info(const ages_host_api* host, const void* bytes, uint64_t byte_count,
                                            uint32_t mesh, ages_facerig_dna_mesh_info* out);
ages_result ages_facerig_epic_dna_mesh_read(const ages_host_api* host, const void* bytes, uint64_t byte_count,
                                            uint32_t mesh, ages_facerig_dna_mesh* out);

AGES_END_C

#endif /* AGES_FACERIG_EPIC_H */
