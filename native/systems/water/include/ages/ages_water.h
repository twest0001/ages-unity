/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_water.h - water bodies (ocean, lake, river), Gerstner waves, water
 * queries, buoyancy and water-surface tile selection. Public C API of the
 * "water" system library (docs/systems/water/DESIGN.md).
 *
 * The library is the CPU half only. It owns no GPU resource and never moves a
 * rigid body: it returns forces and the host applies them.
 *
 * Conventions (ARCHITECTURE section 2):
 *   - Positions, directions, lengths and velocities are in the host's space and
 *     units. "Height" means dot(p, space.up). The "wave plane" has x =
 *     dot(p, space.forward) and y = dot(p, space.right).
 *   - Physical parameters carry their unit in the field name (_m, _kg_m3,
 *     _n_s_m, _kmh). The library scales them by space.meters_per_unit.
 *   - Mass is in kg, so force is kg * unit / s^2 (newtons for metre hosts) and
 *     inertia is kg * unit^2.
 *
 * Threading (ARCHITECTURE section 4):
 *   MAIN   never concurrent with any other call into this system;
 *   READ   concurrent with other READ and RANGE calls;
 *   RANGE  job-safe over a disjoint index range;
 *   ANY    pure function of its arguments.
 *
 * Every table function takes the plugin context first and returns ages_result.
 * The caller sets `size` and `version` of every input struct and of every
 * output struct that has them.
 */
#ifndef AGES_WATER_H
#define AGES_WATER_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_WATER_API_MAJOR 1u
#define AGES_WATER_API_MINOR 0u
#define AGES_WATER_STATE_SCHEMA 1u

/* Limits (also answered by desc->query with the lower-case names). */
#define AGES_WATER_MAX_WORLDS 8u
#define AGES_WATER_MAX_BODIES 1024u           /* per world */
#define AGES_WATER_MAX_SPLINE_POINTS 4096u    /* per body */
#define AGES_WATER_MAX_ISLANDS 64u            /* per body */
#define AGES_WATER_MAX_ISLAND_POINTS 1024u
#define AGES_WATER_MAX_WAVE_SETS 256u         /* per context */
#define AGES_WATER_MAX_WAVES 128u             /* per wave set */
#define AGES_WATER_MAX_EXCLUSIONS 256u        /* per world */
#define AGES_WATER_MAX_TERRAINS 64u           /* per context */
#define AGES_WATER_MAX_TERRAIN_SIDE 4097u
#define AGES_WATER_MAX_HULLS 1024u            /* per context */
#define AGES_WATER_MAX_HULL_VERTICES 50u
#define AGES_WATER_MAX_HULL_EDGES 144u
#define AGES_WATER_MAX_FACE_VERTICES 10u
#define AGES_WATER_MAX_FLOATERS 65536u        /* per world */
#define AGES_WATER_MAX_PONTOONS 32u           /* per floater; masks are 32-bit */
#define AGES_WATER_MAX_SHAPES 16u             /* per floater */

AGES_DEFINE_HANDLE(ages_water_world);
AGES_DEFINE_HANDLE(ages_water_waves);   /* a wave set; belongs to the context */
AGES_DEFINE_HANDLE(ages_water_body);    /* belongs to a world */
AGES_DEFINE_HANDLE(ages_water_floater); /* belongs to a world */

/* ---- world ----------------------------------------------------------------- */

typedef struct ages_water_world_desc {
    uint32_t size; uint32_t version;    /* AGES_WATER_WORLD_DESC_VERSION */
    float gravity;                      /* units / s^2, > 0, towards -up [9.8 m] */
    float water_density_kg_m3;          /* shape buoyancy [1000] */
    float water_drag;                   /* shape drag coefficient [1] */
    float water_lift;                   /* shape lift coefficient [0] */
    uint32_t max_subdivisions;          /* reserved, <= 4: boxes and hulls are clipped exactly [2] */
    float min_subdivision_volume_m3;    /* [1.953125] */
} ages_water_world_desc;
#define AGES_WATER_WORLD_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_water_world_desc, 32);

/* ---- waves ----------------------------------------------------------------- */

/* One Gerstner wave. The direction is a unit vector in the wave plane. */
typedef struct ages_water_wave {
    float dir_x, dir_y;
    float wavelength_m;                 /* > 0 */
    float amplitude_m;                  /* >= 0 */
    float steepness;                    /* 0..1 */
    uint32_t _pad0;
} ages_water_wave;
AGES_ASSERT_SIZE(ages_water_wave, 24);

/* Parameters of the wave generator. The same values give the same waves.
 * Defaults in brackets are UE 5.9's, converted from centimetres. */
typedef struct ages_water_wave_gen {
    uint32_t size; uint32_t version;    /* AGES_WATER_WAVE_GEN_VERSION */
    uint32_t num_waves;                 /* [16] 1..AGES_WATER_MAX_WAVES */
    int32_t  seed;                      /* [0] */
    float randomness;                   /* [0] */
    float min_wavelength_m;             /* [5.21] */
    float max_wavelength_m;             /* [60] */
    float wavelength_falloff;           /* [2] */
    float min_amplitude_m;              /* [0.04] */
    float max_amplitude_m;              /* [0.8] */
    float amplitude_falloff;            /* [2] */
    float wind_angle_rad;               /* [0] from forward towards right */
    float direction_spread_rad;         /* [1325 degrees] */
    float small_steepness;              /* [0.4] */
    float large_steepness;              /* [0.2] */
    float steepness_falloff;            /* [1] */
} ages_water_wave_gen;
#define AGES_WATER_WAVE_GEN_VERSION 1u
AGES_ASSERT_SIZE(ages_water_wave_gen, 64);

/* ---- assets ---------------------------------------------------------------- */

/* A height grid under the water (a baked terrain). Sample (column c, row r) is
 * at origin + right * c * spacing + forward * r * spacing, with height
 * heights[r * columns + c] measured as dot(p, up). The data is copied. */
typedef struct ages_water_terrain_desc {
    uint32_t size; uint32_t version;    /* AGES_WATER_TERRAIN_DESC_VERSION */
    uint32_t columns, rows;             /* >= 2, <= AGES_WATER_MAX_TERRAIN_SIDE */
    ages_vec3 origin;
    float spacing;                      /* > 0 */
    const float* heights;               /* columns * rows, finite */
} ages_water_terrain_desc;
#define AGES_WATER_TERRAIN_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_water_terrain_desc, 40);

/* A closed convex hull for shape buoyancy, in shape space. Faces are listed one
 * after another in face_indices, face_vertex_counts[f] indices each, wound so
 * that the normal points outwards. The data is copied. */
typedef struct ages_water_hull_desc {
    uint32_t size; uint32_t version;    /* AGES_WATER_HULL_DESC_VERSION */
    uint32_t vertex_count;
    uint32_t face_count;
    const ages_vec3* vertices;
    const uint32_t* face_vertex_counts;
    const uint32_t* face_indices;
} ages_water_hull_desc;
#define AGES_WATER_HULL_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_water_hull_desc, 40);

/* ---- water bodies ---------------------------------------------------------- */

#define AGES_WATER_BODY_RIVER 0   /* open spline down the middle */
#define AGES_WATER_BODY_LAKE  1   /* closed outline, water inside */
#define AGES_WATER_BODY_OCEAN 2   /* closed outline of the land, water outside */

#define AGES_WATER_BODY_AUTO_TANGENTS 1u /* ignore the tangents, compute smooth ones */
#define AGES_WATER_BODY_DISABLED      2u
#define AGES_WATER_BODY_NO_WAVES      4u

typedef struct ages_water_spline_point {
    ages_vec3 position;
    float width;                        /* rivers: full width at this point */
    ages_vec3 arrive_tangent;           /* cubic Hermite */
    float depth;                        /* rivers and the lake fallback */
    ages_vec3 leave_tangent;
    float velocity;                     /* flow speed along the spline */
} ages_water_spline_point;
AGES_ASSERT_SIZE(ages_water_spline_point, 48);

/* A land polygon inside a body: no water within its outline. */
typedef struct ages_water_island {
    const ages_vec3* points;
    uint32_t count;
    uint32_t _pad0;
} ages_water_island;
AGES_ASSERT_SIZE(ages_water_island, 16);

typedef struct ages_water_body_desc {
    uint32_t size; uint32_t version;    /* AGES_WATER_BODY_DESC_VERSION */
    int32_t  type;                      /* AGES_WATER_BODY_RIVER / LAKE / OCEAN */
    int32_t  priority;                  /* higher wins where tiles overlap */
    uint32_t flags;                     /* AGES_WATER_BODY_* flags */
    uint32_t point_count;               /* river >= 2, lake and ocean >= 3 */
    const ages_water_spline_point* points;
    ages_water_waves waves;             /* 0 = calm; ignored by rivers */
    uint64_t terrain_id;                /* 0 = no height grid */
    float height_offset;                /* added to the surface height (tides) */
    float fixed_depth;                  /* used where nothing else gives a depth [5.12 m] */
    float target_wave_mask_depth;       /* waves fade out in water shallower than this [20.48 m] */
    float ocean_fallback_depth;         /* ocean depth with no terrain [30 m] */
    uint32_t island_count;
    uint32_t _pad0;
    const ages_water_island* islands;
    uint64_t user_id;                   /* returned to the host in debug data */
} ages_water_body_desc;
#define AGES_WATER_BODY_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_water_body_desc, 88);

typedef struct ages_water_body_info {
    uint32_t size; uint32_t version;    /* AGES_WATER_BODY_INFO_VERSION */
    int32_t  type;
    uint32_t body_index;                /* index into gpu_data's bodies */
    float max_wave_height;
    float length;                       /* spline length */
    ages_vec3 bounds_min, bounds_max;   /* host space, including waves */
} ages_water_body_info;
#define AGES_WATER_BODY_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_water_body_info, 48);

/* An oriented box with no water in it (a hull, a tunnel). */
typedef struct ages_water_exclusion {
    ages_vec3 center; float _pad0;
    ages_quat rotation;
    ages_vec3 half_extents; float _pad1;
    ages_water_body body;               /* 0 = every body */
} ages_water_exclusion;
AGES_ASSERT_SIZE(ages_water_exclusion, 56);

/* ---- queries --------------------------------------------------------------- */

#define AGES_WATER_QUERY_WAVES             1u
#define AGES_WATER_QUERY_SIMPLE_WAVES      2u /* with WAVES: cosine heights only, cheaper */
#define AGES_WATER_QUERY_IGNORE_EXCLUSIONS 4u

#define AGES_WATER_SAMPLE_HAS_BODY 1u /* the point is over or under a body's area */
#define AGES_WATER_SAMPLE_IN_WATER 2u /* immersion > 0 */
#define AGES_WATER_SAMPLE_EXCLUDED 4u /* inside an exclusion box; immersion is 0 */

typedef struct ages_water_sample {
    ages_water_body body;
    uint32_t flags;                     /* AGES_WATER_SAMPLE_* */
    float immersion;                    /* surface height - point height */
    ages_vec3 surface_position;         /* with waves */
    float depth;                        /* of water at this place, with waves */
    ages_vec3 normal;                   /* surface normal, with waves */
    float wave_height;
    ages_vec3 velocity;                 /* flow */
    float plane_height;                 /* height of the surface without waves */
} ages_water_sample;
AGES_ASSERT_SIZE(ages_water_sample, 64);

/* ---- buoyancy --------------------------------------------------------------- */

typedef struct ages_water_pontoon {
    ages_vec3 position;                 /* body space */
    float radius;                       /* > 0 */
    uint32_t flags;                     /* reserved, 0 */
    uint32_t _pad0;
} ages_water_pontoon;
AGES_ASSERT_SIZE(ages_water_pontoon, 24);

#define AGES_WATER_SHAPE_BOX  1
#define AGES_WATER_SHAPE_HULL 2

typedef struct ages_water_shape {
    int32_t kind;                       /* AGES_WATER_SHAPE_* */
    uint32_t _pad0;
    ages_transform local;               /* shape in body space, with scale */
    ages_vec3 half_extents;             /* box */
    float _pad1;
    uint64_t hull_id;                   /* hull */
} ages_water_shape;
AGES_ASSERT_SIZE(ages_water_shape, 80);

#define AGES_WATER_FLOAT_CENTER_ON_COM       1u   /* pontoon positions are about the centre of mass */
#define AGES_WATER_FLOAT_DRAG                2u
#define AGES_WATER_FLOAT_RIVER_FORCES        4u
#define AGES_WATER_FLOAT_ALWAYS_LATERAL_PUSH 8u
#define AGES_WATER_FLOAT_CURRENT_UPSTREAM    16u  /* keep the current when moving fast upstream */
#define AGES_WATER_FLOAT_DOWNSTREAM_TURN     32u
#define AGES_WATER_FLOAT_WAVES               64u
#define AGES_WATER_FLOAT_SIMPLE_WAVES        128u

/* Pontoon tuning. Defaults in brackets match UE 5.9 after unit conversion. */
typedef struct ages_water_buoyancy {
    uint32_t size; uint32_t version;    /* AGES_WATER_BUOYANCY_VERSION */
    uint32_t flags;                     /* AGES_WATER_FLOAT_* [CENTER_ON_COM|RIVER_FORCES|WAVES] */
    uint32_t river_pontoon_index;       /* [0] */
    float buoyancy_coefficient_n_m3;    /* force per submerged volume [1000] */
    float damp_n_s_m;                   /* vertical damping [1000] */
    float damp2_n_s2_m2;                /* [100] */
    float ramp_min_speed_kmh;           /* [20] */
    float ramp_max_speed_kmh;           /* [50] */
    float ramp_max;                     /* [1] */
    float max_force_n;                  /* per pontoon [50000] */
    float drag_coefficient;             /* UE's value [20] */
    float drag_coefficient2;            /* UE's value [0.01] */
    float angular_drag_coefficient;     /* [1] */
    float max_drag_speed_kmh;           /* [15] */
    float shore_push_factor;            /* negative pushes to the middle [0.3] */
    float river_path_width_m;           /* [3] */
    float max_shore_push_m_s2;          /* [3] */
    float water_velocity_strength;      /* [0.01] */
    float max_water_accel_m_s2;         /* [100] */
    float downstream_strength;          /* 0..1 [0.05] */
    float downstream_stiffness;         /* [20] */
    float downstream_damping;           /* [5] */
    float downstream_max_accel;         /* UE's value [10] */
    ages_vec3 downstream_axis;          /* body space */
    float _pad0;
} ages_water_buoyancy;
#define AGES_WATER_BUOYANCY_VERSION 1u
AGES_ASSERT_SIZE(ages_water_buoyancy, 112);

#define AGES_WATER_FLOATER_PONTOONS 1
#define AGES_WATER_FLOATER_SHAPES   2

typedef struct ages_water_floater_desc {
    uint32_t size; uint32_t version;    /* AGES_WATER_FLOATER_DESC_VERSION */
    int32_t  mode;                      /* AGES_WATER_FLOATER_* */
    uint32_t pontoon_count;
    uint32_t shape_count;
    uint32_t _pad0;
    const ages_water_pontoon* pontoons;
    const ages_water_shape* shapes;
    ages_water_buoyancy buoyancy;
    uint64_t user_id;
} ages_water_floater_desc;
#define AGES_WATER_FLOATER_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_water_floater_desc, 160);

/* The rigid body behind a floater, this step. */
typedef struct ages_water_floater_state {
    ages_water_floater floater;
    ages_quat rotation;
    ages_vec3 position;
    float mass_kg;                      /* > 0 */
    ages_vec3 linear_velocity;
    uint32_t pontoon_mask;              /* enabled pontoons; 0 = all */
    ages_vec3 angular_velocity;         /* rad/s */
    uint32_t flags;                     /* reserved, 0 */
    ages_vec3 center_of_mass;           /* world position */
    float _pad0;
    ages_vec3 inertia;                  /* diagonal, about the body axes */
    float _pad1;
} ages_water_floater_state;
AGES_ASSERT_SIZE(ages_water_floater_state, 104);

#define AGES_WATER_RESULT_IN_WATER 1u

/* Apply `force` and `torque` (about the centre of mass) as forces, and `accel`
 * and `angular_accel` as accelerations (independent of mass). */
typedef struct ages_water_floater_result {
    ages_water_floater floater;
    ages_vec3 force;
    uint32_t flags;                     /* AGES_WATER_RESULT_* */
    ages_vec3 torque;
    uint32_t in_water_mask;             /* by pontoon or shape index */
    ages_vec3 accel;
    uint32_t entered_mask;              /* entered the water this step */
    ages_vec3 angular_accel;            /* rad/s^2 */
    uint32_t exited_mask;
    ages_water_body body;               /* deepest body, or 0 */
    float immersion;                    /* greatest immersion */
    float submerged_fraction;           /* 0..1 */
} ages_water_floater_result;
AGES_ASSERT_SIZE(ages_water_floater_result, 88);

/* ---- surface ------------------------------------------------------------------ */

typedef struct ages_water_surface_desc {
    uint32_t size; uint32_t version;    /* AGES_WATER_SURFACE_DESC_VERSION */
    ages_vec3 center;                   /* of the water zone */
    float half_extent_forward;
    float half_extent_right;
    float tile_size;                    /* leaf tile side [24 m] */
    uint32_t lod_count;                 /* 1..12: tile grid mesh densities */
    float lod_scale;                    /* distance of the first level change */
    float far_extent;                   /* ocean skirt beyond the zone; 0 = none */
    uint32_t flags;                     /* reserved, 0 */
} ages_water_surface_desc;
#define AGES_WATER_SURFACE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_water_surface_desc, 48);

typedef struct ages_water_select_params {
    uint32_t size; uint32_t version;    /* AGES_WATER_SELECT_PARAMS_VERSION */
    ages_vec3 camera;
    float height_morph;                 /* ignored: derived from the camera height */
    float planes[24];                   /* up to 6 x (nx, ny, nz, d); inside: dot(n,p)+d >= 0 */
    uint32_t plane_count;               /* 0 = no culling */
    uint32_t flags;                     /* reserved, 0 */
} ages_water_select_params;
#define AGES_WATER_SELECT_PARAMS_VERSION 1u
AGES_ASSERT_SIZE(ages_water_select_params, 128);

#define AGES_WATER_TILE_MORPH      1u /* vertices morph towards the next level */
#define AGES_WATER_TILE_MORPH_TWICE 2u
#define AGES_WATER_TILE_FAR        4u /* part of the far skirt */

typedef struct ages_water_tile {
    ages_vec3 center;
    float height_morph;
    float size_forward, size_right;
    uint32_t lod;
    uint32_t density;                   /* which tile grid mesh to draw, 0 = finest */
    uint32_t body_index;
    uint32_t flags;                     /* AGES_WATER_TILE_* */
} ages_water_tile;
AGES_ASSERT_SIZE(ages_water_tile, 40);

/* GPU buffers; the HLSL structs must match (query "gpu_layout" answers
 * sizeof(ages_water_gpu_wave) | sizeof(ages_water_gpu_body) << 16). */
typedef struct ages_water_gpu_wave {
    float dir_x, dir_y;
    float wavelength;                   /* host units */
    float amplitude;                    /* host units */
    float steepness;
    float angular_speed;                /* rad/s */
    float _pad0, _pad1;
} ages_water_gpu_wave;
AGES_ASSERT_SIZE(ages_water_gpu_wave, 32);

typedef struct ages_water_gpu_body {
    uint32_t wave_first, wave_count;
    float target_wave_mask_depth;
    float max_wave_height;
    float surface_height;               /* flat bodies */
    int32_t type;
    float fixed_depth;
    uint32_t _pad0;
} ages_water_gpu_body;
AGES_ASSERT_SIZE(ages_water_gpu_body, 32);

/* A grid of water facts for shaders. Texel (x, y) is centred at corner + right *
 * (x + 0.5) * texel_size + forward * (y + 0.5) * texel_size. */
typedef struct ages_water_info_desc {
    uint32_t size; uint32_t version;    /* AGES_WATER_INFO_DESC_VERSION */
    ages_vec3 corner;
    float texel_size;
    uint32_t width, height;
} ages_water_info_desc;
#define AGES_WATER_INFO_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_water_info_desc, 32);

typedef struct ages_water_info_texel {
    float surface_height;
    float depth;
    float flow_forward, flow_right;
    int32_t body_index;                 /* -1 = no water */
    float coverage;                     /* 0..1 */
} ages_water_info_texel;
AGES_ASSERT_SIZE(ages_water_info_texel, 24);

typedef struct ages_water_debug_pontoon {
    ages_water_floater floater;
    uint32_t pontoon;
    float immersion;
    ages_vec3 position;
    float radius;
    ages_vec3 surface_position;
    float force_up;
} ages_water_debug_pontoon;
AGES_ASSERT_SIZE(ages_water_debug_pontoon, 48);

/* ---- function table ------------------------------------------------------------ */

typedef struct ages_water_api {
    uint32_t size; uint32_t version; /* sizeof(ages_water_api), AGES_WATER_API_MINOR */

    /* ANY: fill `out` with the defaults above, in host units. */
    ages_result (AGES_CALL *default_world)(ages_plugin_ctx* ctx, ages_water_world_desc* out);
    ages_result (AGES_CALL *default_wave_gen)(ages_plugin_ctx* ctx, ages_water_wave_gen* out);
    ages_result (AGES_CALL *default_body)(ages_plugin_ctx* ctx, int32_t type, ages_water_body_desc* out);
    ages_result (AGES_CALL *default_buoyancy)(ages_plugin_ctx* ctx, ages_water_buoyancy* out);

    /* MAIN */
    ages_result (AGES_CALL *world_create)(ages_plugin_ctx* ctx, const ages_water_world_desc* desc, ages_water_world* out);
    ages_result (AGES_CALL *world_destroy)(ages_plugin_ctx* ctx, ages_water_world world);
    ages_result (AGES_CALL *world_set)(ages_plugin_ctx* ctx, ages_water_world world, const ages_water_world_desc* desc);

    /* MAIN (waves_get is READ). A wave set in use by a body cannot be destroyed. */
    ages_result (AGES_CALL *waves_create_generated)(ages_plugin_ctx* ctx, const ages_water_wave_gen* gen, ages_water_waves* out);
    ages_result (AGES_CALL *waves_create_explicit)(ages_plugin_ctx* ctx, const ages_water_wave* waves, uint32_t count,
                                                   ages_water_waves* out);
    ages_result (AGES_CALL *waves_destroy)(ages_plugin_ctx* ctx, ages_water_waves waves);
    /* BUFFER_TOO_SMALL: *count holds the required count. */
    ages_result (AGES_CALL *waves_get)(ages_plugin_ctx* ctx, ages_water_waves waves, ages_water_wave* out,
                                       uint32_t capacity, uint32_t* count);

    /* MAIN: assets under host-chosen ids (non-zero), copied. Registering an
     * existing id replaces it. */
    ages_result (AGES_CALL *terrain_register)(ages_plugin_ctx* ctx, uint64_t terrain_id, const ages_water_terrain_desc* desc);
    ages_result (AGES_CALL *terrain_unregister)(ages_plugin_ctx* ctx, uint64_t terrain_id);
    ages_result (AGES_CALL *hull_register)(ages_plugin_ctx* ctx, uint64_t hull_id, const ages_water_hull_desc* desc);
    ages_result (AGES_CALL *hull_unregister)(ages_plugin_ctx* ctx, uint64_t hull_id);

    /* MAIN (body_info is READ) */
    ages_result (AGES_CALL *body_create)(ages_plugin_ctx* ctx, ages_water_world world, const ages_water_body_desc* desc,
                                         ages_water_body* out);
    ages_result (AGES_CALL *body_set)(ages_plugin_ctx* ctx, ages_water_world world, ages_water_body body,
                                      const ages_water_body_desc* desc);
    ages_result (AGES_CALL *body_destroy)(ages_plugin_ctx* ctx, ages_water_world world, ages_water_body body);
    ages_result (AGES_CALL *body_info)(ages_plugin_ctx* ctx, ages_water_world world, ages_water_body body,
                                       ages_water_body_info* out);
    /* Replaces every exclusion box of the world. */
    ages_result (AGES_CALL *exclusion_set)(ages_plugin_ctx* ctx, ages_water_world world,
                                           const ages_water_exclusion* exclusions, uint32_t count);

    /* READ: where several bodies cover a point, the greatest immersion wins. */
    ages_result (AGES_CALL *query)(ages_plugin_ctx* ctx, ages_water_world world, double time, const ages_vec3* positions,
                                   uint32_t count, uint32_t flags, ages_water_sample* out);

    /* MAIN */
    ages_result (AGES_CALL *floater_create)(ages_plugin_ctx* ctx, ages_water_world world, const ages_water_floater_desc* desc,
                                            ages_water_floater* out);
    ages_result (AGES_CALL *floater_set)(ages_plugin_ctx* ctx, ages_water_world world, ages_water_floater floater,
                                         const ages_water_floater_desc* desc);
    ages_result (AGES_CALL *floater_destroy)(ages_plugin_ctx* ctx, ages_water_world world, ages_water_floater floater);
    /* MAIN: validates and copies the states; each floater at most once. Between
     * step_begin and step_end only step_range and READ calls are allowed on the
     * world; others return AGES_ERR_STATE. */
    ages_result (AGES_CALL *step_begin)(ages_plugin_ctx* ctx, ages_water_world world, double time, float dt,
                                        const ages_water_floater_state* states, uint32_t count);
    /* RANGE over the states of step_begin. results[i] belongs to states[i]; only
     * [first, first + count) is written. */
    ages_result (AGES_CALL *step_range)(ages_plugin_ctx* ctx, ages_water_world world, uint32_t first, uint32_t count,
                                        ages_water_floater_result* results);
    /* MAIN */
    ages_result (AGES_CALL *step_end)(ages_plugin_ctx* ctx, ages_water_world world);

    /* MAIN: rebuild the tile quadtree from the current bodies. Creating, changing
     * or destroying a body discards the tree; surface_select returns
     * AGES_ERR_STATE until the next build. */
    ages_result (AGES_CALL *surface_build)(ages_plugin_ctx* ctx, ages_water_world world, const ages_water_surface_desc* desc);
    /* READ */
    ages_result (AGES_CALL *surface_select)(ages_plugin_ctx* ctx, ages_water_world world,
                                            const ages_water_select_params* params, ages_water_tile* out,
                                            uint32_t capacity, uint32_t* count);
    /* READ: bodies are in body_index order; pass null and capacity 0 for counts
     * (returns BUFFER_TOO_SMALL). */
    ages_result (AGES_CALL *gpu_data)(ages_plugin_ctx* ctx, ages_water_world world,
                                      ages_water_gpu_body* bodies, uint32_t body_capacity, uint32_t* body_count,
                                      ages_water_gpu_wave* waves, uint32_t wave_capacity, uint32_t* wave_count);
    /* RANGE over texel index y * width + x; `texels` is the whole grid. */
    ages_result (AGES_CALL *info_bake_range)(ages_plugin_ctx* ctx, ages_water_world world,
                                             const ages_water_info_desc* desc, uint32_t first, uint32_t count,
                                             ages_water_info_texel* texels);
    /* READ: pontoons of the last finished step. */
    ages_result (AGES_CALL *debug_snapshot)(ages_plugin_ctx* ctx, ages_water_world world,
                                            ages_water_debug_pontoon* out, uint32_t capacity, uint32_t* count);
} ages_water_api;
AGES_ASSERT_SIZE(ages_water_api, 8 + 32 * 8);

AGES_END_C

#endif /* AGES_WATER_H */
