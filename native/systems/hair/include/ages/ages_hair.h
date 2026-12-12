/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_hair.h - strand hair and fur: groom cooking, surface binding, guide
 * simulation and LOD. Public C API of the "hair" system library
 * (docs/systems/hair/DESIGN.md).
 *
 * The library simulates guide curves on the CPU and owns no GPU resource. It
 * writes one displacement per guide point; the engine interpolates and draws the
 * render strands with the cooked records of ages_hair_asset.h.
 *
 * Conventions (ARCHITECTURE section 2):
 *   - Positions are in host units. Physical parameters carry their unit in the
 *     field name (_m, _mm, _m_s, _m_s2, _gpa, _g_cm3) and are scaled with
 *     ages_host_api.space.meters_per_unit. No axis is assumed: the default
 *     gravity is built from space->up.
 *   - "Instance space" is the local space of one hair instance. Grooms are
 *     authored in it, simulation state lives in it, and skinned root vertices are
 *     passed in it. The instance transform maps it to world space (uniform scale).
 *
 * Threading (ARCHITECTURE section 4):
 *   MAIN   never concurrent with any other call into this system;
 *   READ   concurrent with other READ and RANGE calls;
 *   RANGE  job-safe over disjoint item ranges;
 *   ANY    pure function of its arguments, any thread; editor/offline cooking
 *          may use host parallel_for.
 *
 * Frame: frame_begin (MAIN) -> simulate_range over [0, item_count) (RANGE) ->
 * frame_end (MAIN). One work item is one guide curve.
 *
 * Every table function takes the plugin context first and returns ages_result.
 */
#ifndef AGES_HAIR_H
#define AGES_HAIR_H

#include "ages/ages_hair_asset.h"

AGES_BEGIN_C

#define AGES_HAIR_API_MAJOR 1u
#define AGES_HAIR_API_MINOR 0u
#define AGES_HAIR_STATE_SCHEMA 1u
/* `version` of instance_desc and of the groom_info, binding_info, instance_info,
 * frame_info, stats and lod structs. The caller sets size and version. */
#define AGES_HAIR_STRUCT_VERSION 1u

/* Limits (also answered by desc->query with the lower-case names). */
#define AGES_HAIR_MAX_ASSETS 256u              /* "max_assets" */
#define AGES_HAIR_MAX_INSTANCES 256u           /* "max_instances" */
#define AGES_HAIR_MAX_CURVES 1048576u          /* "max_curves", per groom */
#define AGES_HAIR_MAX_GUIDES 65536u            /* "max_guides", per groom */
#define AGES_HAIR_MAX_POINTS_PER_CURVE 256u    /* render curves */
#define AGES_HAIR_MAX_POINTS_PER_GUIDE 32u
#define AGES_HAIR_MAX_COLLIDERS 128u           /* "max_colliders", per instance */
#define AGES_HAIR_CURVE_SAMPLES 8u             /* along-strand parameter curves */

#define AGES_HAIR_ERR_BINDING_MISMATCH (-100)  /* binding built for another groom or mesh */
#define AGES_HAIR_ERR_BAD_CURVES       (-101)  /* cook input unusable; details logged */

AGES_DEFINE_HANDLE(ages_hair_instance);

/* ---- simulation parameters ------------------------------------------------ */
#define AGES_HAIR_SOLVER_NONE     0 /* guides follow the skinned rest shape */
#define AGES_HAIR_SOLVER_SPRINGS  1 /* stretch + angular springs (default) */
#define AGES_HAIR_SOLVER_RODS     2 /* Cosserat stretch + bend rods (M3; UNSUPPORTED before) */

#define AGES_HAIR_PARAM_SOLVE_STRETCH     (1u << 0)
#define AGES_HAIR_PARAM_PROJECT_STRETCH   (1u << 1)
#define AGES_HAIR_PARAM_SOLVE_BEND        (1u << 2)
#define AGES_HAIR_PARAM_PROJECT_BEND      (1u << 3)
#define AGES_HAIR_PARAM_SOLVE_COLLISION   (1u << 4)
#define AGES_HAIR_PARAM_PROJECT_COLLISION (1u << 5)
#define AGES_HAIR_PARAM_LOCAL_SPACE       (1u << 6) /* motion is scaled by the two velocity scales; clear = full motion */

/* set_params clamps to valid ranges and rejects non-finite values. The *_scale
 * arrays are sampled linearly at u = i / (AGES_HAIR_CURVE_SAMPLES - 1). */
typedef struct ages_hair_params {
    uint32_t size; uint32_t version; /* AGES_HAIR_PARAMS_VERSION */
    int32_t  solver;                 /* AGES_HAIR_SOLVER_* */
    uint32_t flags;                  /* AGES_HAIR_PARAM_* */
    uint32_t steps_per_second;       /* fixed solver rate */
    uint32_t max_steps_per_frame;
    uint32_t iterations;             /* constraint iterations per step */
    uint32_t _pad0;
    float    gravity_m_s2[3];        /* world space */
    float    air_drag;               /* 0..1 */
    float    air_velocity_m_s[3];    /* world space; frame_input adds wind */
    float    linear_velocity_scale;  /* 0..1, with LOCAL_SPACE */
    float    angular_velocity_scale; /* 0..1, with LOCAL_SPACE */
    float    teleport_distance_m;    /* per frame; above it the guides reset */
    float    stretch_damping;        /* 0..1 */
    float    bend_damping;           /* 0..1 */
    float    stretch_stiffness_gpa;
    float    bend_stiffness_gpa;
    float    static_friction;
    float    kinetic_friction;
    float    collision_radius_mm;
    float    thickness_mm;           /* strand diameter used for mass and compliance */
    float    density_g_cm3;
    float    viscosity;              /* 0..1 strand-strand velocity blend (M3) */
    float    gravity_preloading;     /* 0..1, springs solver */
    uint32_t viscosity_grid;         /* cells per axis (M3) */
    float    bend_scale[AGES_HAIR_CURVE_SAMPLES];
    float    stretch_scale[AGES_HAIR_CURVE_SAMPLES];
    float    radius_scale[AGES_HAIR_CURVE_SAMPLES];    /* collision radius */
    float    thickness_scale[AGES_HAIR_CURVE_SAMPLES];
} ages_hair_params;
#define AGES_HAIR_PARAMS_VERSION 1u
AGES_ASSERT_SIZE(ages_hair_params, 248);

/* ---- cooking --------------------------------------------------------------- */
#define AGES_HAIR_COOK_RANDOMIZE_GUIDES    (1u << 0)
#define AGES_HAIR_COOK_UNIQUE_GUIDE        (1u << 1) /* each strand follows one guide */
#define AGES_HAIR_COOK_KEEP_ORDER          (1u << 2) /* no curve shuffle (LOD then drops regions) */
#define AGES_HAIR_COOK_IMPORTED_GUIDES     (1u << 3) /* use the curves marked in guide_flags */

typedef struct ages_hair_cook_settings {
    uint32_t size; uint32_t version; /* AGES_HAIR_COOK_VERSION */
    uint32_t points_per_guide;       /* 4, 8, 16 or 32 */
    uint32_t points_per_strand;      /* resample render curves; 0 = keep */
    float    guide_density;          /* guides as a fraction of strands */
    uint32_t max_guides;
    float    curve_decimation;       /* 0..1 fraction of strands kept */
    float    vertex_decimation;      /* 0..1 fraction of points kept */
    float    strand_smoothing;       /* 0..1, guides only */
    float    default_thickness_mm;   /* used when the input has no radii */
    uint32_t flags;                  /* AGES_HAIR_COOK_* */
    uint32_t seed;
} ages_hair_cook_settings;
#define AGES_HAIR_COOK_VERSION 1u
AGES_ASSERT_SIZE(ages_hair_cook_settings, 48);

/* One hair group as flat curve arrays, instance space, host units. Curve i is
 * positions[curve_offsets[i] .. curve_offsets[i+1]), root first. */
typedef struct ages_hair_groom_desc {
    uint32_t size; uint32_t version; /* AGES_HAIR_COOK_VERSION */
    uint32_t point_count;
    uint32_t curve_count;
    const ages_vec3* positions;      /* [point_count] */
    const uint32_t*  curve_offsets;  /* [curve_count + 1], ascending, last = point_count */
    const float*     radii;          /* [point_count], host units; optional */
    const float*     root_uvs;       /* [curve_count * 2]; optional */
    const uint8_t*   guide_flags;    /* [curve_count], nonzero = imported guide; optional */
} ages_hair_groom_desc;
AGES_ASSERT_SIZE(ages_hair_groom_desc, 56);

/* The rest surface a groom grows on, in the groom's space. */
typedef struct ages_hair_mesh_desc {
    uint32_t size; uint32_t version; /* AGES_HAIR_COOK_VERSION */
    uint32_t vertex_count;
    uint32_t index_count;            /* 3 per triangle */
    const ages_vec3* positions;      /* [vertex_count] */
    const uint32_t*  indices;        /* [index_count] */
    const float*     uvs;            /* [vertex_count * 2]; optional */
} ages_hair_mesh_desc;
AGES_ASSERT_SIZE(ages_hair_mesh_desc, 40);

typedef struct ages_hair_binding_settings {
    uint32_t size; uint32_t version; /* AGES_HAIR_COOK_VERSION */
    float    max_distance_m;         /* root farther than this fails the cook; 0 = no limit */
    uint32_t flags;                  /* reserved, 0 */
} ages_hair_binding_settings;
AGES_ASSERT_SIZE(ages_hair_binding_settings, 16);

/* ---- queries --------------------------------------------------------------- */
typedef struct ages_hair_groom_info {
    uint32_t size; uint32_t version;
    uint32_t curve_count, point_count;
    uint32_t guide_count, guide_point_count;
    uint32_t points_per_guide, max_points_per_curve;
    float    bounds_min[3], bounds_max[3];
    float    max_radius, max_strand_length;
    uint64_t content_hash;
} ages_hair_groom_info;
AGES_ASSERT_SIZE(ages_hair_groom_info, 72);

typedef struct ages_hair_binding_info {
    uint32_t size; uint32_t version;
    uint32_t curve_count, guide_count;
    uint32_t unique_vertex_count, unique_triangle_count;
    uint32_t mesh_vertex_count, mesh_index_count;
    uint64_t groom_hash, mesh_hash, content_hash;
} ages_hair_binding_info;
AGES_ASSERT_SIZE(ages_hair_binding_info, 56);

/* ---- instances ------------------------------------------------------------- */
typedef struct ages_hair_instance_desc {
    uint32_t size; uint32_t version;
    ages_asset_id groom;              /* registered groom */
    ages_asset_id binding;            /* registered binding of that groom; 0 = rigid */
    const ages_hair_params* params;   /* null = default_params */
} ages_hair_instance_desc;
AGES_ASSERT_SIZE(ages_hair_instance_desc, 32);

typedef struct ages_hair_instance_info {
    uint32_t size; uint32_t version;
    uint32_t curve_count, point_count;
    uint32_t guide_count, guide_point_count;
    uint32_t points_per_guide;
    uint32_t unique_vertex_count;     /* 0 without a binding */
    uint32_t steps_last_frame;
    uint32_t _pad0;
} ages_hair_instance_info;
AGES_ASSERT_SIZE(ages_hair_instance_info, 40);

/* ---- frame ----------------------------------------------------------------- */
#define AGES_HAIR_COLLIDER_SPHERE  1 /* a = centre */
#define AGES_HAIR_COLLIDER_CAPSULE 2 /* a, b = segment ends */
#define AGES_HAIR_COLLIDER_BOX     3 /* a = centre, b = half extents, rot; radius rounds it */

typedef struct ages_hair_collider {
    int32_t   type;             /* AGES_HAIR_COLLIDER_* */
    float     radius;           /* host units */
    ages_vec3 a;                /* world space */
    ages_vec3 b;
    ages_quat rot;
    ages_vec3 linear_velocity;  /* host units per second */
    ages_vec3 angular_velocity; /* rad/s about a (box) or the segment centre */
} ages_hair_collider;
AGES_ASSERT_SIZE(ages_hair_collider, 72);

#define AGES_HAIR_FRAME_SIMULATE (1u << 0) /* clear: follow the skinned rest shape */
#define AGES_HAIR_FRAME_RESET    (1u << 1) /* snap to the skinned rest shape first */

/* One entry per instance to update. The views are retained until frame_end
 * returns. out_deltas receives ages_hair_gpu_guide_delta[guide_point_count],
 * guide-major (guide g, point p at g * points_per_guide + p). */
typedef struct ages_hair_frame_input {
    ages_hair_instance instance;
    uint32_t       flags;            /* AGES_HAIR_FRAME_* */
    float          dt;               /* seconds, >= 0 */
    ages_transform transform;        /* instance -> world */
    ages_cview     skinned_vertices; /* ages_vec3[unique_vertex_count], instance space,
                                        binding order; empty without a binding */
    ages_cview     colliders;        /* ages_hair_collider[], world space */
    ages_vec3      wind_m_s;         /* world space */
    uint32_t       _pad0;
    ages_view      out_deltas;
} ages_hair_frame_input;
AGES_ASSERT_SIZE(ages_hair_frame_input, 152);

typedef struct ages_hair_frame_info {
    uint32_t size; uint32_t version;
    uint32_t item_count;     /* pass [0, item_count) to simulate_range */
    uint32_t instance_count;
    uint32_t max_steps;      /* largest step count of any instance this frame */
    uint32_t _pad0;
} ages_hair_frame_info;
AGES_ASSERT_SIZE(ages_hair_frame_info, 24);

typedef struct ages_hair_stats {
    uint32_t size; uint32_t version;
    uint32_t instance_count, guide_count;
    uint32_t point_count, max_steps;
    uint32_t contact_count, reset_count;
    uint64_t frame_ns;       /* frame_begin to frame_end */
} ages_hair_stats;
AGES_ASSERT_SIZE(ages_hair_stats, 40);

typedef struct ages_hair_lod {
    uint32_t size; uint32_t version;
    float    curve_fraction; /* draw the first curve_count strand curves */
    float    width_scale;    /* multiply strand radius by this */
    uint32_t curve_count;
    uint32_t simulate;       /* 0: skip AGES_HAIR_FRAME_SIMULATE at this size */
} ages_hair_lod;
AGES_ASSERT_SIZE(ages_hair_lod, 24);

typedef struct ages_hair_debug_point {
    ages_vec3 position;      /* instance space */
    uint32_t  guide;
} ages_hair_debug_point;
AGES_ASSERT_SIZE(ages_hair_debug_point, 16);

/* ---- the function table (ages_plugin_desc.api) ----------------------------- */
typedef struct ages_hair_api {
    uint32_t size; uint32_t version; /* sizeof(ages_hair_api), AGES_HAIR_API_MINOR */

    /* ANY: the caller sets size and version of `out`. */
    ages_result (AGES_CALL *default_params)(ages_plugin_ctx* ctx, ages_hair_params* out);
    ages_result (AGES_CALL *default_cook_settings)(ages_plugin_ctx* ctx, ages_hair_cook_settings* out);

    /* ANY (editor/offline): the blob is streamed to `out`. */
    ages_result (AGES_CALL *groom_cook)(ages_plugin_ctx* ctx, const ages_hair_groom_desc* desc,
                                        const ages_hair_cook_settings* settings, const ages_writer* out);
    /* MAIN (editor/offline; may use host parallel_for). The groom must be registered. */
    ages_result (AGES_CALL *binding_cook)(ages_plugin_ctx* ctx, ages_asset_id groom, const ages_hair_mesh_desc* mesh,
                                          const ages_hair_binding_settings* settings, const ages_writer* out);

    /* MAIN: validates the blob and keeps a copy under the host-chosen nonzero id. */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, ages_asset_id id, const void* blob, uint64_t blob_size);
    /* MAIN: AGES_ERR_STATE while an instance uses it. */
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, ages_asset_id id);
    /* READ */
    ages_result (AGES_CALL *groom_info)(ages_plugin_ctx* ctx, ages_asset_id id, ages_hair_groom_info* out);
    ages_result (AGES_CALL *binding_info)(ages_plugin_ctx* ctx, ages_asset_id id, ages_hair_binding_info* out);

    /* MAIN */
    ages_result (AGES_CALL *instance_create)(ages_plugin_ctx* ctx, const ages_hair_instance_desc* desc,
                                             ages_hair_instance* out_instance);
    ages_result (AGES_CALL *instance_destroy)(ages_plugin_ctx* ctx, ages_hair_instance instance);
    ages_result (AGES_CALL *instance_set_params)(ages_plugin_ctx* ctx, ages_hair_instance instance,
                                                 const ages_hair_params* params);
    /* READ */
    ages_result (AGES_CALL *instance_get_params)(ages_plugin_ctx* ctx, ages_hair_instance instance, ages_hair_params* out);
    ages_result (AGES_CALL *instance_info)(ages_plugin_ctx* ctx, ages_hair_instance instance, ages_hair_instance_info* out);

    /* MAIN: each instance at most once. An invalid entry fails the whole call. */
    ages_result (AGES_CALL *frame_begin)(ages_plugin_ctx* ctx, const ages_hair_frame_input* inputs, uint32_t count,
                                         ages_hair_frame_info* out);
    /* RANGE: begin < end <= item_count. */
    ages_result (AGES_CALL *simulate_range)(ages_plugin_ctx* ctx, uint32_t begin, uint32_t end);
    /* MAIN: releases the retained views. out_stats may be null. */
    ages_result (AGES_CALL *frame_end)(ages_plugin_ctx* ctx, ages_hair_stats* out_stats);

    /* READ: screen_pixels = projected height of the instance bounds. */
    ages_result (AGES_CALL *lod_evaluate)(ages_plugin_ctx* ctx, ages_hair_instance instance, float screen_pixels,
                                          float bias, ages_hair_lod* out);

    /* READ: ages_hair_debug_point per guide point. AGES_ERR_BUFFER_TOO_SMALL sets out_count. */
    ages_result (AGES_CALL *debug_guides)(ages_plugin_ctx* ctx, ages_hair_instance instance, ages_view out,
                                          uint32_t* out_count);
} ages_hair_api;

AGES_END_C

#endif /* AGES_HAIR_H */
