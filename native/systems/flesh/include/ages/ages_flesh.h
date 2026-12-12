/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_flesh.h - volumetric soft bodies: tetrahedral FEM tissue (XPBD, fixed
 * corotated), skeleton-driven kinematic vertices, soft attachments, volume links,
 * muscle activation along fiber fields, collision with simple shapes, and a render
 * mesh carried by the tetrahedra. Public C API of the "flesh" system library.
 * Design: docs/systems/flesh/DESIGN.md. Our own contract; the library behind it is
 * ported from Unreal Engine 5.9 and is covered by the Unreal Engine EULA.
 *
 * Engine-neutral. Positions, lengths and velocities are in the host's space and
 * units (ages_space); the library works in metres and converts with
 * meters_per_unit at this boundary. Material values are SI. Mass is kilograms,
 * time seconds, angles radians. Quaternions are (x, y, z, w). "L" in comments is
 * the host length unit.
 *
 * Spaces:
 *   component  the space of the skinned mesh's root. Cooked meshes and bone
 *              transforms are in this space.
 *   world      the host's world space. component_to_world maps component to world.
 *              The simulation runs in world space; colliders are world space.
 *
 * Threading (docs/ARCHITECTURE.md section 4):
 *   MAIN  never concurrent with any other call into this system. step may fan out
 *         through host->parallel_for (AGES_CAP_HOST_PARALLEL).
 *   READ  concurrent with other READ and RANGE calls.
 *   RANGE job-safe over a disjoint item range; never allocates.
 *   ANY   touches no registered state: callable from any thread at any time.
 *
 * Every table function takes the plugin context first and returns ages_result.
 * Structs with size/version: the caller sets both (version = AGES_FLESH_DESC_VERSION).
 */
#ifndef AGES_FLESH_H
#define AGES_FLESH_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_FLESH_API_MAJOR 1u
#define AGES_FLESH_API_MINOR 0u
#define AGES_FLESH_STATE_SCHEMA 1u
#define AGES_FLESH_DESC_VERSION 1u

/* Limits (also answered by desc->query with the lower-case names, e.g. "max_tets"). */
#define AGES_FLESH_MAX_INSTANCES 4096u
#define AGES_FLESH_MAX_VERTICES 262144u         /* tet-mesh vertices per asset */
#define AGES_FLESH_MAX_TETS 1048576u            /* per asset */
#define AGES_FLESH_MAX_RENDER_VERTICES 1048576u /* per binding */
#define AGES_FLESH_MAX_BONES 1024u
#define AGES_FLESH_MAX_INFLUENCES 4u            /* bones per kinematic vertex */
#define AGES_FLESH_MAX_MUSCLES 1024u
#define AGES_FLESH_MAX_COLLIDERS 256u           /* per instance per step */
#define AGES_FLESH_MAX_SUBSTEPS 16u
#define AGES_FLESH_MAX_ITERATIONS 64u
#define AGES_FLESH_INDEX_NONE 0xFFFFFFFFu

#define AGES_FLESH_ERR_DEGENERATE_MESH -100 /* cook: no valid tet, or no surface to mesh */
#define AGES_FLESH_ERR_ASSET_MISMATCH  -101 /* binding cooked for another asset */

AGES_DEFINE_HANDLE(ages_flesh_instance);

#define AGES_FLESH_BLOB_ASSET   AGES_FOURCC('F', 'L', 'S', 'H')
#define AGES_FLESH_BLOB_BINDING AGES_FOURCC('F', 'B', 'N', 'D')

/* ---- shared types ---------------------------------------------------------- */

typedef struct ages_flesh_vec4 {
    float x, y, z, w; /* tangents: w = bitangent sign */
} ages_flesh_vec4;
AGES_ASSERT_SIZE(ages_flesh_vec4, 16);

/* Bone influences of one tet vertex. bones[] index the asset's bone list; unused
 * entries have weight 0. Weights are normalized at cook time. */
typedef struct ages_flesh_influence {
    uint16_t bones[4]; /* AGES_FLESH_MAX_INFLUENCES */
    float    weights[4];
} ages_flesh_influence;
AGES_ASSERT_SIZE(ages_flesh_influence, 24);

/* Asset material. Per-tet stiffness = youngs_modulus_pa * stiffness map. */
typedef struct ages_flesh_material {
    float youngs_modulus_pa; /* default 100000 */
    float poisson_ratio;     /* default 0.45; clamped to [0, 0.499] */
    float density_kg_m3;     /* default 1000 */
    float _pad0;
} ages_flesh_material;
AGES_ASSERT_SIZE(ages_flesh_material, 16);

/* Per-instance solver settings. */
typedef struct ages_flesh_params {
    uint32_t size; uint32_t version;
    uint32_t substeps;          /* default 4 */
    uint32_t iterations;        /* per substep, default 2 */
    float    stiffness_scale;   /* multiplies Young's modulus, default 1 */
    float    damping;           /* share of velocity removed per 1/60 s [0, 1] (5.9), default 0.01 */
    float    local_damping;     /* toward the body's rigid motion [0, 1], default 0 */
    float    collision_thickness; /* L added to every collider */
    float    friction;          /* [0, 1], default 0.2 */
    uint32_t flags;             /* AGES_FLESH_PARAM_* */
} ages_flesh_params;
AGES_ASSERT_SIZE(ages_flesh_params, 40);
#define AGES_FLESH_PARAM_NO_COLLISION   1u
#define AGES_FLESH_PARAM_NO_ATTACHMENTS 2u
#define AGES_FLESH_PARAM_NO_MUSCLES     4u
/* The volume constraint also resists compression. Without it the library keeps the
 * 5.9 behaviour: only expansion past the rest volume is corrected. */
#define AGES_FLESH_PARAM_TWO_SIDED_VOLUME 8u

/* ---- cooking --------------------------------------------------------------- */

/* One muscle (5.9 FMuscleActivationData). Its tets are those whose tet_muscles
 * entry names this muscle. */
typedef struct ages_flesh_muscle_desc {
    uint32_t name_id;                    /* ages_name_id of the muscle's name */
    uint32_t flags;                      /* reserved, 0 */
    float    fiber_length_ratio_at_max;  /* (0, 1], default 0.5: fiber length at activation 1 */
    float    length_ratio_threshold;     /* (0, 1), default 0.75: origin-insertion ratio that gives activation 1 */
    float    contraction_volume_scale;   /* default 1 = volume preserving */
    float    inflation_volume_scale;     /* default 1 */
    ages_cview origin_vertices;          /* uint32_t tet-mesh vertex indices */
    ages_cview insertion_vertices;       /* uint32_t */
} ages_flesh_muscle_desc;
AGES_ASSERT_SIZE(ages_flesh_muscle_desc, 72);

/* Soft attachment (position target): pulls `vertex` toward where bone `bone`
 * would carry its bind position. */
typedef struct ages_flesh_attachment {
    uint32_t vertex;
    uint32_t bone;
    float    stiffness; /* N/m, > 0 */
    float    damping;   /* [0, 1] */
} ages_flesh_attachment;
AGES_ASSERT_SIZE(ages_flesh_attachment, 16);

/* Volume constraint across four vertices that need not form a tet of the mesh
 * (e.g. skin layer to muscle surface). */
typedef struct ages_flesh_volume_link {
    uint32_t vertices[4];
    float    stiffness; /* Pa, > 0 */
} ages_flesh_volume_link;
AGES_ASSERT_SIZE(ages_flesh_volume_link, 20);

/* Closed triangle surface to a tet mesh (lattice mesher). */
typedef struct ages_flesh_tetrahedralize_desc {
    uint32_t size; uint32_t version;
    float    cell_size; /* L */
    uint32_t flags;     /* AGES_FLESH_TETMESH_* */
    ages_cview positions; /* ages_vec3 */
    ages_cview indices;   /* uint32_t, 3 per triangle */
} ages_flesh_tetrahedralize_desc;
AGES_ASSERT_SIZE(ages_flesh_tetrahedralize_desc, 64);
#define AGES_FLESH_TETMESH_INSIDE_ONLY 1u /* keep only cells whose centre is inside (default keeps surface cells too) */

typedef struct ages_flesh_asset_cook_desc {
    uint32_t size; uint32_t version;
    uint32_t flags;      /* reserved, 0 */
    uint32_t _pad0;
    ages_cview positions;        /* ages_vec3 per vertex, component space, bind pose */
    ages_cview tets;             /* uint32_t[4] per element (stride >= 16) */
    ages_cview kinematic;        /* float per vertex, >= 1 = driven by bones; count 0 = none */
    ages_cview influences;       /* ages_flesh_influence per vertex; count 0 = no bones */
    ages_cview stiffness_map;    /* float per tet, multiplies Young's modulus; count 0 = 1 */
    ages_cview bone_name_ids;    /* uint32_t per asset bone */
    ages_cview bind_pose;        /* ages_transform per asset bone, component space */
    ages_cview tet_muscles;      /* uint32_t per tet: muscle index or AGES_FLESH_INDEX_NONE; count 0 = none */
    ages_cview attachments;      /* ages_flesh_attachment */
    ages_cview volume_links;     /* ages_flesh_volume_link */
    const ages_flesh_muscle_desc* muscles;
    uint32_t muscle_count;
    uint32_t _pad1;
    ages_flesh_material material;
} ages_flesh_asset_cook_desc;
AGES_ASSERT_SIZE(ages_flesh_asset_cook_desc, 288);

typedef struct ages_flesh_binding_cook_desc {
    uint32_t size; uint32_t version;
    uint32_t flags;    /* reserved, 0 */
    uint32_t _pad0;
    const void* asset_blob; /* the cooked asset */
    uint64_t asset_blob_size;
    ages_cview positions;   /* ages_vec3 per render vertex, same bind pose as the asset */
    ages_cview normals;     /* ages_vec3 per render vertex */
    ages_cview tangents;    /* ages_flesh_vec4 per render vertex; count 0 = no tangent output */
} ages_flesh_binding_cook_desc;
AGES_ASSERT_SIZE(ages_flesh_binding_cook_desc, 104);

/* ---- assets ---------------------------------------------------------------- */

#define AGES_FLESH_REG_RETAIN 1u /* keep a pointer to the host's bytes; they must outlive the registration */

typedef struct ages_flesh_asset_info {
    uint32_t size; uint32_t version;
    uint32_t kind;                 /* AGES_FLESH_BLOB_* */
    uint32_t flags;
    uint32_t vertex_count;         /* ASSET */
    uint32_t tet_count;            /* ASSET */
    uint32_t kinematic_count;      /* ASSET */
    uint32_t muscle_count;         /* ASSET */
    uint32_t bone_count;           /* ASSET */
    uint32_t color_count;          /* ASSET: constraint colours */
    uint32_t render_vertex_count;  /* BINDING */
    uint32_t _pad0;
    uint64_t content_hash;         /* FNV-1a-64 of the payload */
    uint64_t asset_hash;           /* BINDING: content hash of its asset */
} ages_flesh_asset_info;
AGES_ASSERT_SIZE(ages_flesh_asset_info, 64);

/* ---- colliders ------------------------------------------------------------- */

/* Type numbers 1, 2, 4 match the cloth system's collider types. */
#define AGES_FLESH_COLLIDER_SPHERE  1 /* p0, radius0 */
#define AGES_FLESH_COLLIDER_CAPSULE 2 /* p0, p1, radius0 */
#define AGES_FLESH_COLLIDER_BOX     4 /* p0 = centre, rotation, half_extents */
#define AGES_FLESH_COLLIDER_PLANE   6 /* p0 = point on the plane, p1 = unit outward normal */

typedef struct ages_flesh_collider {
    int32_t  type;
    uint32_t flags;     /* reserved, 0 */
    ages_vec3 p0; float radius0; /* world, L */
    ages_vec3 p1; float radius1;
    ages_quat rotation;
    ages_vec3 half_extents; uint32_t _pad0;
} ages_flesh_collider;
AGES_ASSERT_SIZE(ages_flesh_collider, 72);

/* ---- instances ------------------------------------------------------------- */

#define AGES_FLESH_INSTANCE_DISABLED 1u /* created disabled */
#define AGES_FLESH_INSTANCE_SERIAL   2u /* step never fans out inside this instance */

typedef struct ages_flesh_instance_desc {
    uint32_t size; uint32_t version;
    uint64_t asset_id;
    const ages_flesh_params* params; /* null = defaults (copied) */
    const uint32_t* bone_map;        /* asset bone i -> instance bone bone_map[i]; null = identity */
    uint32_t bone_count;             /* instance bones passed by every step item */
    uint32_t flags;                  /* AGES_FLESH_INSTANCE_* */
    uint64_t user;
    float teleport_distance;         /* L in one step; 0 = off */
    float teleport_rotation;         /* radians in one step; 0 = off */
} ages_flesh_instance_desc;
AGES_ASSERT_SIZE(ages_flesh_instance_desc, 56);

#define AGES_FLESH_CMD_ENABLE  1
#define AGES_FLESH_CMD_DISABLE 2
#define AGES_FLESH_CMD_RESET   3 /* next step starts from the skinned pose with zero velocity */

typedef struct ages_flesh_command {
    ages_flesh_instance instance;
    int32_t  type; /* AGES_FLESH_CMD_* */
    uint32_t arg;
} ages_flesh_command;
AGES_ASSERT_SIZE(ages_flesh_command, 16);

#define AGES_FLESH_STATE_ENABLED    1u
#define AGES_FLESH_STATE_TELEPORTED 2u
#define AGES_FLESH_STATE_RESET      4u /* command, teleport or non-finite recovery */

/* ---- per-frame step -------------------------------------------------------- */

#define AGES_FLESH_STEP_TELEPORT    1u /* move with the component without inertia */
#define AGES_FLESH_STEP_RESET       2u
#define AGES_FLESH_STEP_NO_SIMULATE 4u /* only place kinematic vertices */

typedef struct ages_flesh_step_item {
    ages_flesh_instance instance;
    ages_transform component_to_world;
    ages_vec3 gravity;          /* world, L/s^2 */
    float     dt;               /* seconds; 0 = no advance */
    uint32_t  flags;            /* AGES_FLESH_STEP_* */
    uint32_t  bone_offset;      /* first of the instance's bone_count transforms in frame->bones */
    uint32_t  collider_offset;  /* into frame->colliders */
    uint32_t  collider_count;
    float     velocity_scale;   /* [0, 1]: share of component motion felt by the tissue */
    uint32_t  activation_offset; /* into frame->activations */
    uint32_t  activation_count; /* 0 = all muscles automatic; else the asset's muscle_count */
    uint32_t  _pad0;
} ages_flesh_step_item;
AGES_ASSERT_SIZE(ages_flesh_step_item, 104);

typedef struct ages_flesh_step_result {
    ages_vec3 bounds_min; /* world */
    ages_vec3 bounds_max;
    uint32_t  flags;      /* AGES_FLESH_STATE_* */
    ages_result result;   /* this item's own result */
} ages_flesh_step_result;
AGES_ASSERT_SIZE(ages_flesh_step_result, 32);

typedef struct ages_flesh_step_frame {
    uint32_t size; uint32_t version;
    const ages_flesh_step_item* items; /* an instance appears at most once */
    uint32_t item_count;
    uint32_t flags;                    /* reserved, 0 */
    const ages_transform* bones;       /* component-space bone transforms, concatenated */
    uint64_t bone_total;
    const ages_flesh_collider* colliders;
    uint64_t collider_total;
    const float* activations;          /* per muscle: [0, 1] from the host, or < 0 = automatic */
    uint64_t activation_total;
    ages_flesh_step_result* results;   /* optional (null) */
    float    max_dt;                   /* seconds; 0 = 1/30 */
    uint32_t _pad0;
} ages_flesh_step_frame;
AGES_ASSERT_SIZE(ages_flesh_step_frame, 88);

/* ---- render write-back ----------------------------------------------------- */

#define AGES_FLESH_SPACE_COMPONENT 0 /* uses the component_to_world of the last step */
#define AGES_FLESH_SPACE_WORLD     1

typedef struct ages_flesh_deform_item {
    ages_flesh_instance instance;
    uint64_t binding_id;    /* a registered binding cooked for the instance's asset */
    uint32_t vertex_offset; /* first output vertex in the frame's views */
    int32_t  space;         /* AGES_FLESH_SPACE_* */
} ages_flesh_deform_item;
AGES_ASSERT_SIZE(ages_flesh_deform_item, 24);

typedef struct ages_flesh_deform_frame {
    uint32_t size; uint32_t version;
    const ages_flesh_deform_item* items;
    uint32_t item_count;
    uint32_t _pad0;
    ages_view positions; /* ages_vec3 out */
    ages_view normals;   /* ages_vec3 out; data null = skip */
    ages_view tangents;  /* ages_flesh_vec4 out; data null = skip */
} ages_flesh_deform_frame;
AGES_ASSERT_SIZE(ages_flesh_deform_frame, 96);

/* ---- read-back, debug, statistics ----------------------------------------- */

typedef struct ages_flesh_instance_info {
    uint32_t size; uint32_t version;
    uint64_t asset_id;
    uint64_t user;
    uint32_t vertex_count;
    uint32_t tet_count;
    uint32_t muscle_count;
    uint32_t flags;      /* AGES_FLESH_STATE_* */
    uint32_t substeps;
    uint32_t iterations;
    ages_vec3 bounds_min;
    ages_vec3 bounds_max;
    double   time;       /* simulated seconds */
} ages_flesh_instance_info;
AGES_ASSERT_SIZE(ages_flesh_instance_info, 80);

#define AGES_FLESH_DEBUG_TETS         1u
#define AGES_FLESH_DEBUG_SURFACE      2u
#define AGES_FLESH_DEBUG_KINEMATIC    4u
#define AGES_FLESH_DEBUG_ATTACHMENTS  8u
#define AGES_FLESH_DEBUG_FIBERS       16u
#define AGES_FLESH_DEBUG_COLLIDERS    32u
#define AGES_FLESH_DEBUG_VOLUME_LINKS 64u

typedef struct ages_flesh_debug_line {
    ages_vec3 a;     /* world */
    uint32_t  color; /* 0xAARRGGBB */
    ages_vec3 b;
    uint32_t  what;  /* AGES_FLESH_DEBUG_* */
} ages_flesh_debug_line;
AGES_ASSERT_SIZE(ages_flesh_debug_line, 32);

typedef struct ages_flesh_stats {
    uint32_t size; uint32_t version;
    uint32_t instances;
    uint32_t enabled_instances;
    uint64_t vertices;    /* enabled instances */
    uint64_t tets;
    uint64_t asset_bytes;
    uint64_t state_bytes;
} ages_flesh_stats;
AGES_ASSERT_SIZE(ages_flesh_stats, 48);

/* ---- function table -------------------------------------------------------- */

typedef struct ages_flesh_api {
    uint32_t size; uint32_t version; /* sizeof(ages_flesh_api), AGES_FLESH_API_MINOR */

    /* ANY */
    ages_result (AGES_CALL *params_default)(ages_plugin_ctx* ctx, ages_flesh_params* out_params);
    ages_result (AGES_CALL *material_default)(ages_plugin_ctx* ctx, ages_flesh_material* out_material);
    ages_result (AGES_CALL *muscle_default)(ages_plugin_ctx* ctx, ages_flesh_muscle_desc* out_muscle);

    /* ANY. out_positions: ages_vec3; out_tets: uint32_t[4]. Counts are always written;
     * AGES_ERR_BUFFER_TOO_SMALL if either view is too small (data null, count 0 to query). */
    ages_result (AGES_CALL *tetrahedralize)(ages_plugin_ctx* ctx, const ages_flesh_tetrahedralize_desc* desc,
                                            const ages_view* out_positions, uint32_t* out_vertex_count,
                                            const ages_view* out_tets, uint32_t* out_tet_count);
    ages_result (AGES_CALL *asset_cook)(ages_plugin_ctx* ctx, const ages_flesh_asset_cook_desc* desc, const ages_writer* out);
    ages_result (AGES_CALL *binding_cook)(ages_plugin_ctx* ctx, const ages_flesh_binding_cook_desc* desc, const ages_writer* out);

    /* MAIN. asset_id is chosen by the host and is the same after a hot-swap. */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, uint64_t asset_id, const void* blob, uint64_t blob_size, uint32_t flags);
    /* MAIN: AGES_ERR_STATE while an instance uses it. */
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, uint64_t asset_id);
    /* READ */
    ages_result (AGES_CALL *asset_info)(ages_plugin_ctx* ctx, uint64_t asset_id, ages_flesh_asset_info* out_info);

    /* MAIN */
    ages_result (AGES_CALL *instance_create)(ages_plugin_ctx* ctx, const ages_flesh_instance_desc* desc, ages_flesh_instance* out_instance);
    ages_result (AGES_CALL *instance_destroy)(ages_plugin_ctx* ctx, ages_flesh_instance instance);
    ages_result (AGES_CALL *instance_set_params)(ages_plugin_ctx* ctx, ages_flesh_instance instance, const ages_flesh_params* params);
    /* MAIN: stale handles are skipped; returns the first error. */
    ages_result (AGES_CALL *instances_command)(ages_plugin_ctx* ctx, const ages_flesh_command* commands, uint32_t count);

    /* RANGE over frame->items [begin, end). */
    ages_result (AGES_CALL *step_range)(ages_plugin_ctx* ctx, const ages_flesh_step_frame* frame, uint32_t begin, uint32_t end);
    /* MAIN: all items; may fan out. Results equal step_range over the whole frame. */
    ages_result (AGES_CALL *step)(ages_plugin_ctx* ctx, const ages_flesh_step_frame* frame);
    /* RANGE over frame->items [begin, end). */
    ages_result (AGES_CALL *deform_range)(ages_plugin_ctx* ctx, const ages_flesh_deform_frame* frame, uint32_t begin, uint32_t end);

    /* READ */
    ages_result (AGES_CALL *instance_info)(ages_plugin_ctx* ctx, ages_flesh_instance instance, ages_flesh_instance_info* out_info);
    ages_result (AGES_CALL *instance_read_vertices)(ages_plugin_ctx* ctx, ages_flesh_instance instance, int32_t space,
                                                    const ages_view* out_positions);
    ages_result (AGES_CALL *instance_read_activations)(ages_plugin_ctx* ctx, ages_flesh_instance instance,
                                                       float* out_activations, uint32_t capacity, uint32_t* out_count);
    ages_result (AGES_CALL *debug_lines)(ages_plugin_ctx* ctx, ages_flesh_instance instance, uint32_t what,
                                         ages_flesh_debug_line* out_lines, uint32_t capacity, uint32_t* out_count);
    ages_result (AGES_CALL *stats)(ages_plugin_ctx* ctx, ages_flesh_stats* out_stats);
} ages_flesh_api;

AGES_END_C

#endif /* AGES_FLESH_H */
