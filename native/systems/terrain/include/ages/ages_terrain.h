/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_terrain.h - public ABI of the terrain system (docs/systems/terrain/DESIGN.md).
 *
 * A terrain is a heightfield split into components. The library selects levels of
 * detail, culls, writes the GPU texel data, answers queries, exports collision,
 * edits heights and weights at runtime and builds grass and foliage instances.
 * The host owns every texture, buffer and draw call.
 *
 * Lead-owned contract. Tracks implement it as written and send changes to the lead.
 *
 * SPACE. Grid column x runs along space.right, grid row y along space.forward and
 * heights along space.up. A point of the terrain, in world space, is
 *     origin + x * spacing_right * right + y * spacing_forward * forward + h * up
 * where h = ((int32)u16 - 32768) * height_step. Positions, lengths and heights in
 * this header are host units; angles are radians. There is no rotation or scale.
 *
 * WINDING. Front faces are those for which cross(v1 - v0, v2 - v0), computed with
 * the host's own component-wise cross product, points toward space.up. Quads are
 * split on the diagonal from sample (x, y) to sample (x + 1, y + 1).
 *
 * THREADS. MAIN: never concurrent with any other call into this system. READ:
 * concurrent with READ and RANGE. RANGE: job-safe over a disjoint [begin, end);
 * writes only its own part of the caller's output.
 *
 * OUTPUT VIEWS must be tightly packed (stride == element size) unless a comment
 * says otherwise. A view too small gives AGES_ERR_BUFFER_TOO_SMALL and no write.
 */
#ifndef AGES_TERRAIN_H
#define AGES_TERRAIN_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_TERRAIN_API_MAJOR 1u
#define AGES_TERRAIN_API_MINOR 0u
#define AGES_TERRAIN_STATE_SCHEMA 1u

/* Limits (also answered by desc->query with the lower-case names). */
#define AGES_TERRAIN_MAX_ASSETS 256u
#define AGES_TERRAIN_MAX_TERRAINS 64u
#define AGES_TERRAIN_MAX_VIEWS 16u               /* per terrain */
#define AGES_TERRAIN_MAX_COMPONENTS_SIDE 512u
#define AGES_TERRAIN_MIN_SUBSECTION_VERTS 8u
#define AGES_TERRAIN_MAX_SUBSECTION_VERTS 256u   /* powers of two only */
#define AGES_TERRAIN_MAX_ATLAS_SIDE 16384u
#define AGES_TERRAIN_MAX_LODS 8u
#define AGES_TERRAIN_MAX_LAYERS 16u
#define AGES_TERRAIN_MAX_GRASS_VARIETIES 32u     /* per terrain */
#define AGES_TERRAIN_MAX_FOLIAGE_SETS 64u        /* per terrain */
#define AGES_TERRAIN_MAX_FOLIAGE_TYPES 64u       /* per set or simulation */
#define AGES_TERRAIN_MAX_FOLIAGE_INSTANCES 4194304u /* per set */

#define AGES_TERRAIN_HEIGHT_MID 32768u           /* the u16 that means height 0 */
#define AGES_TERRAIN_HOLE_THRESHOLD 170u         /* visibility > this removes (UE 2/3) */
#define AGES_TERRAIN_HOLE_MATERIAL 255u          /* collision cell material of a hole */
#define AGES_TERRAIN_UNPAINTED_MATERIAL 254u     /* collision cell material with no layer weight */
#define AGES_TERRAIN_NO_LAYER 0xFFFFFFFFu

AGES_DEFINE_HANDLE(ages_terrain_inst);
AGES_DEFINE_HANDLE(ages_terrain_view);
AGES_DEFINE_HANDLE(ages_terrain_foliage_set);

/* ---- assets and instances ------------------------------------------------ */

typedef struct ages_terrain_layout {
    uint32_t components_x, components_y;   /* 1..MAX_COMPONENTS_SIDE */
    uint32_t subsections;                  /* 1 or 2 per component side */
    uint32_t subsection_verts;             /* power of two, MIN..MAX_SUBSECTION_VERTS */
    float    spacing_right;                /* > 0, between samples along space.right */
    float    spacing_forward;              /* > 0 */
    float    height_step;                  /* > 0, height per u16 step */
    uint32_t _pad0;
} ages_terrain_layout;
AGES_ASSERT_SIZE(ages_terrain_layout, 32);
/* Derived: quads_per_component = subsections * (subsection_verts - 1);
 * grid_x = components_x * quads_per_component + 1; samples = grid_x * grid_y;
 * atlas_x = components_x * subsections * subsection_verts (<= MAX_ATLAS_SIDE);
 * lod_count = log2(subsection_verts). */

/* Base data of a terrain. The host owns assets and re-registers them after a
 * hot-swap, before state_load. The library copies everything. */
typedef struct ages_terrain_asset_desc {
    uint32_t size; uint32_t version;       /* AGES_TERRAIN_ASSET_DESC_VERSION */
    ages_terrain_layout layout;
    uint32_t layer_count;                  /* 0..MAX_LAYERS */
    uint32_t flags;                        /* reserved, 0 */
    ages_cview heights;                    /* uint16_t, samples, row-major, x fastest */
    ages_cview weights;                    /* uint8_t, layer_count * samples, one plane per layer; count 0 = layer 0 full */
    ages_cview visibility;                 /* uint8_t, samples; 0 solid .. 255 hole; count 0 = solid */
} ages_terrain_asset_desc;
#define AGES_TERRAIN_ASSET_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_terrain_asset_desc, 120);

/* Level of detail (UE landscape proxy settings; defaults in brackets). */
typedef struct ages_terrain_lod_settings {
    float    lod0_screen_size;             /* [0.5] */
    float    lod0_distribution;            /* [1.25], clamped >= 1.01 */
    float    lod_distribution;             /* [3.0], clamped >= 1.01 */
    float    lod_blend_range;              /* [0.1], (0, 1] */
    int32_t  forced_lod;                   /* [-1 = off] */
    int32_t  max_lod;                      /* [-1 = lod_count - 1] */
    int32_t  collision_lod;                /* [0] default for collision queries */
    uint32_t _pad0;
} ages_terrain_lod_settings;
AGES_ASSERT_SIZE(ages_terrain_lod_settings, 32);

typedef struct ages_terrain_desc {
    uint32_t size; uint32_t version;       /* AGES_TERRAIN_DESC_VERSION */
    uint64_t asset_id;                     /* registered asset */
    ages_vec3 origin;                      /* world position of sample (0, 0) at height 0 */
    uint32_t flags;                        /* reserved, 0 */
    ages_terrain_lod_settings lod;
} ages_terrain_desc;
#define AGES_TERRAIN_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_terrain_desc, 64);

typedef struct ages_terrain_info {
    uint32_t size; uint32_t version;       /* AGES_TERRAIN_INFO_VERSION */
    ages_terrain_layout layout;
    uint32_t layer_count;
    uint32_t lod_count;
    uint32_t grid_x, grid_y;               /* samples */
    uint32_t atlas_x, atlas_y;             /* texels at mip 0 */
    uint64_t asset_id;
    ages_vec3 origin;
    float    min_height, max_height;       /* host units, relative to origin */
    uint32_t content_version;              /* bumped by every edit */
} ages_terrain_info;
#define AGES_TERRAIN_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_terrain_info, 96);

#define AGES_TERRAIN_BLEND_WEIGHT 0        /* UE LB_WeightBlend */
#define AGES_TERRAIN_BLEND_ALPHA  1        /* UE LB_AlphaBlend */
#define AGES_TERRAIN_BLEND_HEIGHT 2        /* UE LB_HeightBlend */
#define AGES_TERRAIN_LAYER_NO_WEIGHT_BLEND 1u /* painting does not renormalise it */

typedef struct ages_terrain_layer_desc {
    uint32_t name_id;                      /* ages_name_id of the layer name */
    int32_t  blend;                        /* AGES_TERRAIN_BLEND_* (host shader; kept for state) */
    uint64_t physics_material_id;          /* host id, 0 = default */
    uint32_t flags;                        /* AGES_TERRAIN_LAYER_* */
    uint32_t _pad0;
} ages_terrain_layer_desc;
AGES_ASSERT_SIZE(ages_terrain_layer_desc, 24);

typedef struct ages_terrain_component_bounds {
    ages_vec3 center;                      /* world */
    float    radius;                       /* bounding sphere */
    float    min_height, max_height;       /* relative to origin */
    uint32_t x, y;                         /* component coordinates; index = y * components_x + x */
} ages_terrain_component_bounds;
AGES_ASSERT_SIZE(ages_terrain_component_bounds, 32);

/* ---- views, level of detail and drawing ----------------------------------- */

typedef struct ages_terrain_view_desc {
    uint32_t size; uint32_t version;       /* AGES_TERRAIN_VIEW_DESC_VERSION */
    uint32_t flags;                        /* reserved, 0 */
    uint32_t _pad0;
} ages_terrain_view_desc;
#define AGES_TERRAIN_VIEW_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_terrain_view_desc, 16);

typedef struct ages_terrain_view_params {
    uint32_t size; uint32_t version;       /* AGES_TERRAIN_VIEW_PARAMS_VERSION */
    ages_vec3 position;                    /* camera, world */
    float    screen_multiple;              /* max(P[0][0], P[1][1]) / 2 of the projection */
    float    lod_distance_scale;           /* 1; larger = coarser */
    uint32_t frustum_plane_count;          /* 0..6; 0 = no culling */
    float    frustum_planes[24];           /* (nx, ny, nz, d) each; inside when dot(n, p) + d >= 0 */
    float    max_distance;                 /* 0 = unlimited */
    uint32_t flags;                        /* reserved, 0 */
} ages_terrain_view_params;
#define AGES_TERRAIN_VIEW_PARAMS_VERSION 1u
AGES_ASSERT_SIZE(ages_terrain_view_params, 136);

/* One visible subsection. Also the GPU instance record (16 bytes). */
typedef struct ages_terrain_draw_instance {
    uint32_t component;                    /* y * components_x + x */
    uint32_t sub_x, sub_y;                 /* subsection within the component */
    uint32_t lod;                          /* mesh LOD = floor(section lod) */
} ages_terrain_draw_instance;
AGES_ASSERT_SIZE(ages_terrain_draw_instance, 16);

typedef struct ages_terrain_draw_list {
    uint32_t size; uint32_t version;       /* AGES_TERRAIN_DRAW_LIST_VERSION */
    uint32_t total;                        /* instances written */
    uint32_t visible_components;
    uint32_t first[8];                     /* per LOD (MAX_LODS): first instance */
    uint32_t count[8];                     /* per LOD: instance count */
} ages_terrain_draw_list;
#define AGES_TERRAIN_DRAW_LIST_VERSION 1u
AGES_ASSERT_SIZE(ages_terrain_draw_list, 80);

/* texels_range kinds. Atlas layout: component (cx, cy), subsection (sx, sy) and
 * vertex (vx, vy) map to texel ((cx * subsections + sx) * V + vx, (cy * ...) + vy)
 * where V = subsection_verts >> mip. Border vertices repeat between subsections. */
#define AGES_TERRAIN_TEXELS_HEIGHT_NORMAL 0 /* RGBA8: height high, height low, normal.right, normal.forward (n * 127.5 + 127.5) */
#define AGES_TERRAIN_TEXELS_WEIGHTS       1 /* RGBA8: layers 4*group .. 4*group+3 */
#define AGES_TERRAIN_TEXELS_VISIBILITY    2 /* R8 */

/* ---- collision and queries ------------------------------------------------- */

typedef struct ages_terrain_collision_info {
    uint32_t size; uint32_t version;       /* AGES_TERRAIN_COLLISION_INFO_VERSION */
    uint32_t samples_per_side;             /* per component: cells_per_side + 1 */
    uint32_t cells_per_side;               /* per component */
    float    spacing_right, spacing_forward; /* between collision samples */
    uint32_t component_count;
    uint32_t _pad0;
} ages_terrain_collision_info;
#define AGES_TERRAIN_COLLISION_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_terrain_collision_info, 32);

#define AGES_TERRAIN_SAMPLE_INSIDE 1u      /* the point is over the terrain */
#define AGES_TERRAIN_SAMPLE_HOLE   2u
typedef struct ages_terrain_sample {
    ages_vec3 position;                    /* surface point along space.up through the query point */
    uint32_t flags;                        /* AGES_TERRAIN_SAMPLE_* */
    ages_vec3 normal;                      /* of the triangle */
    uint32_t layer;                        /* dominant layer, or NO_LAYER */
} ages_terrain_sample;
AGES_ASSERT_SIZE(ages_terrain_sample, 32);

typedef struct ages_terrain_ray {
    ages_vec3 origin;
    float    max_distance;
    ages_vec3 direction;                   /* unit */
    uint32_t flags;                        /* reserved, 0 */
} ages_terrain_ray;
AGES_ASSERT_SIZE(ages_terrain_ray, 32);

#define AGES_TERRAIN_HIT 1u
typedef struct ages_terrain_hit {
    ages_vec3 position;
    float    distance;
    ages_vec3 normal;
    uint32_t flags;                        /* AGES_TERRAIN_HIT */
} ages_terrain_hit;
AGES_ASSERT_SIZE(ages_terrain_hit, 32);

/* ---- edits ------------------------------------------------------------------ */

#define AGES_TERRAIN_BRUSH_RAISE   0       /* strength = height added at the centre (negative lowers) */
#define AGES_TERRAIN_BRUSH_SMOOTH  1       /* strength 0..1 */
#define AGES_TERRAIN_BRUSH_FLATTEN 2       /* towards target_height, strength 0..1 */
#define AGES_TERRAIN_BRUSH_SET     3       /* target_height inside the radius */
#define AGES_TERRAIN_BRUSH_NOISE   4       /* strength = amplitude; seed, noise_scale */
#define AGES_TERRAIN_BRUSH_PAINT   5       /* add weight to `layer`, strength 0..1 */
#define AGES_TERRAIN_BRUSH_ERASE   6       /* remove weight from `layer` */
#define AGES_TERRAIN_BRUSH_HOLE    7       /* cut */
#define AGES_TERRAIN_BRUSH_FILL    8       /* restore solid */

typedef struct ages_terrain_brush {
    uint32_t size; uint32_t version;       /* AGES_TERRAIN_BRUSH_VERSION */
    int32_t  op;                           /* AGES_TERRAIN_BRUSH_* */
    uint32_t layer;                        /* PAINT, ERASE */
    ages_vec3 center;                      /* world; only the horizontal part is used */
    float    radius;                       /* > 0 */
    float    falloff;                      /* 0 hard .. 1 smooth from the centre */
    float    strength;
    float    target_height;                /* relative to origin */
    uint32_t seed;
    float    noise_scale;                  /* noise period, host units */
    uint32_t flags;                        /* reserved, 0 */
} ages_terrain_brush;
#define AGES_TERRAIN_BRUSH_VERSION 1u
AGES_ASSERT_SIZE(ages_terrain_brush, 56);

#define AGES_TERRAIN_DIRTY_HEIGHTS    1u
#define AGES_TERRAIN_DIRTY_WEIGHTS    2u
#define AGES_TERRAIN_DIRTY_VISIBILITY 4u
typedef struct ages_terrain_dirty {
    uint32_t x0, y0, x1, y1;               /* samples, x1/y1 exclusive; all 0 = nothing */
    uint32_t component_x0, component_y0, component_x1, component_y1; /* exclusive; includes normal neighbours */
    uint32_t flags;                        /* AGES_TERRAIN_DIRTY_* */
    uint32_t content_version;
} ages_terrain_dirty;
AGES_ASSERT_SIZE(ages_terrain_dirty, 40);

#define AGES_TERRAIN_REGION_HEIGHTS    0   /* uint16_t */
#define AGES_TERRAIN_REGION_WEIGHTS    1   /* uint8_t, one layer */
#define AGES_TERRAIN_REGION_VISIBILITY 2   /* uint8_t */
typedef struct ages_terrain_rect { uint32_t x, y, width, height; } ages_terrain_rect;
AGES_ASSERT_SIZE(ages_terrain_rect, 16);

/* ---- grass ------------------------------------------------------------------- */

#define AGES_TERRAIN_SCALING_UNIFORM 0     /* scale_right range drives all three */
#define AGES_TERRAIN_SCALING_FREE    1
#define AGES_TERRAIN_SCALING_LOCK_RF 2     /* right = forward, up free (UE LockXY) */

#define AGES_TERRAIN_GRASS_USE_GRID            (1u << 0) /* else Halton */
#define AGES_TERRAIN_GRASS_RANDOM_ROTATION     (1u << 1)
#define AGES_TERRAIN_GRASS_ALIGN_TO_SURFACE    (1u << 2)
#define AGES_TERRAIN_GRASS_ALIGN_TO_TRIANGLES  (1u << 3)
#define AGES_TERRAIN_GRASS_WEIGHT_LIMITS_SCALE (1u << 4)

/* UE FGrassVariety; defaults in brackets. Mesh up is assumed to be space.up. */
typedef struct ages_terrain_grass_variety {
    uint32_t mesh_id;                      /* host mesh entry */
    uint32_t layer;                        /* painted layer whose weight is the density mask */
    uint32_t flags;                        /* [USE_GRID | RANDOM_ROTATION | ALIGN_TO_SURFACE | ALIGN_TO_TRIANGLES] */
    int32_t  scaling;                      /* [UNIFORM] */
    float    density;                      /* instances per 100 square metres [400] */
    float    placement_jitter;             /* [1], 0..1 */
    float    start_cull_distance;          /* host units [100 m] */
    float    end_cull_distance;            /* [100 m] */
    float    allowed_weight_min, allowed_weight_max; /* [0, 1] */
    float    max_scale_weight_attenuation; /* [0.5] */
    float    scale_right_min, scale_right_max;     /* [1, 1] */
    float    scale_forward_min, scale_forward_max; /* [1, 1] */
    float    scale_up_min, scale_up_max;           /* [1, 1] */
    uint32_t seed;
} ages_terrain_grass_variety;
AGES_ASSERT_SIZE(ages_terrain_grass_variety, 72);

typedef struct ages_terrain_grass_info {
    uint32_t sqrt_subsections;             /* cells per component side */
    uint32_t max_per_cell;                 /* instance bound of one cell */
    float    start_cull_distance, end_cull_distance;
} ages_terrain_grass_info;
AGES_ASSERT_SIZE(ages_terrain_grass_info, 16);

typedef struct ages_terrain_grass_cell {
    uint32_t component;
    uint32_t variety;
    uint32_t sub_x, sub_y;
} ages_terrain_grass_cell;
AGES_ASSERT_SIZE(ages_terrain_grass_cell, 16);

typedef struct ages_terrain_grass_view {
    uint32_t size; uint32_t version;       /* AGES_TERRAIN_GRASS_VIEW_VERSION */
    ages_vec3 position;                    /* camera, world */
    float    density_scale;                /* 1; applies to the whole terrain, capped at 1; changes rebuild */
    float    cull_distance_scale;          /* 1 */
    uint32_t build_budget;                 /* most cells returned for building; 0 = all */
    uint32_t flags;                        /* reserved, 0 */
} ages_terrain_grass_view;
#define AGES_TERRAIN_GRASS_VIEW_VERSION 1u
AGES_ASSERT_SIZE(ages_terrain_grass_view, 36);

typedef struct ages_terrain_box { ages_vec3 min, max; } ages_terrain_box; /* world, axis aligned */
AGES_ASSERT_SIZE(ages_terrain_box, 24);

/* ---- foliage ------------------------------------------------------------------ */

#define AGES_TERRAIN_FOLIAGE_RANDOM_YAW        (1u << 0)
#define AGES_TERRAIN_FOLIAGE_ALIGN_TO_NORMAL   (1u << 1)
#define AGES_TERRAIN_FOLIAGE_SPAWNS_IN_SHADE   (1u << 2)
#define AGES_TERRAIN_FOLIAGE_CAN_GROW_IN_SHADE (1u << 3)
#define AGES_TERRAIN_CURVE_SAMPLES 8u      /* curves: evenly spaced on [0, 1], linear between */

/* Placement and simulation settings of one type (UE UFoliageType subset).
 * default_foliage_type fills UE's defaults. Lengths are host units. */
typedef struct ages_terrain_foliage_type_desc {
    uint32_t mesh_id;
    uint32_t flags;                        /* AGES_TERRAIN_FOLIAGE_* */
    int32_t  scaling;                      /* AGES_TERRAIN_SCALING_* */
    uint32_t layer;                        /* required layer, or NO_LAYER */
    uint32_t exclusion_layer;              /* excluding layer, or NO_LAYER */
    float    min_layer_weight;
    float    min_exclusion_layer_weight;
    float    align_max_angle;              /* 0 = unlimited */
    float    random_pitch_angle;
    float    slope_min, slope_max;         /* ground slope from space.up */
    float    height_min, height_max;       /* relative to terrain origin */
    float    offset_up_min, offset_up_max;
    float    scale_right_min, scale_right_max;
    float    scale_forward_min, scale_forward_max;
    float    scale_up_min, scale_up_max;
    float    collision_radius;
    float    shade_radius;
    float    initial_seed_density;         /* seeds per 100 square metres (UE squares a per-10 m value) */
    float    average_spread_distance;
    float    spread_variance;
    int32_t  seeds_per_step;
    int32_t  num_steps;
    int32_t  distribution_seed;
    float    max_initial_seed_offset;
    float    max_initial_age;
    float    max_age;
    float    overlap_priority;
    float    procedural_scale_min, procedural_scale_max;
    float    cull_start_distance, cull_end_distance; /* 0 = never culled */
    float    scale_curve[8];               /* age / max_age -> 0..1 between the procedural scales */
    float    falloff_curve[8];             /* distance from region centre (0..1) -> keep probability */
} ages_terrain_foliage_type_desc;
AGES_ASSERT_SIZE(ages_terrain_foliage_type_desc, 212);

typedef struct ages_terrain_foliage_sim_desc {
    uint32_t size; uint32_t version;       /* AGES_TERRAIN_FOLIAGE_SIM_VERSION */
    float    tile_size;                    /* [100 m] */
    float    tile_overlap;                 /* [0] */
    uint32_t unique_tiles;                 /* [10], 1..64 */
    uint32_t max_steps;                    /* 0 = each type's num_steps */
    int32_t  random_seed;                  /* [42] */
    uint32_t _pad0;
} ages_terrain_foliage_sim_desc;
#define AGES_TERRAIN_FOLIAGE_SIM_VERSION 1u
AGES_ASSERT_SIZE(ages_terrain_foliage_sim_desc, 32);

/* One simulated plant inside a tile; sorted by tile, then creation order. */
typedef struct ages_terrain_foliage_seed {
    float    right, forward;               /* tile-local */
    uint32_t type;                         /* index into the types array */
    float    age;
    float    scale;
    float    yaw, pitch;
    uint32_t tile;                         /* 0..unique_tiles - 1 */
} ages_terrain_foliage_seed;
AGES_ASSERT_SIZE(ages_terrain_foliage_seed, 32);

typedef struct ages_terrain_foliage_region {
    uint32_t size; uint32_t version;       /* AGES_TERRAIN_FOLIAGE_REGION_VERSION */
    float    min_right, min_forward;       /* terrain-local (from origin) */
    float    max_right, max_forward;
    uint32_t flags;                        /* reserved, 0 */
    uint32_t _pad0;
} ages_terrain_foliage_region;
#define AGES_TERRAIN_FOLIAGE_REGION_VERSION 1u
AGES_ASSERT_SIZE(ages_terrain_foliage_region, 32);

typedef struct ages_terrain_foliage_instance {
    ages_transform transform;              /* world */
    uint32_t type;
    uint32_t id;                           /* unique in its set; 0 = not yet added */
} ages_terrain_foliage_instance;
AGES_ASSERT_SIZE(ages_terrain_foliage_instance, 56);

typedef struct ages_terrain_foliage_info {
    uint32_t instance_count;
    uint32_t cell_count;
    uint32_t max_per_cell;                 /* current largest cell: the cull stride bound */
    uint32_t content_version;
} ages_terrain_foliage_info;
AGES_ASSERT_SIZE(ages_terrain_foliage_info, 16);

/* ---- function table ------------------------------------------------------------ */

typedef struct ages_terrain_api {
    uint32_t size; uint32_t version; /* sizeof(ages_terrain_api), AGES_TERRAIN_API_MINOR */

    /* READ: fill defaults. The caller sets size and version where there are any. */
    ages_result (AGES_CALL *default_terrain_desc)(ages_plugin_ctx* ctx, ages_terrain_desc* out);
    ages_result (AGES_CALL *default_grass_variety)(ages_plugin_ctx* ctx, ages_terrain_grass_variety* out);
    ages_result (AGES_CALL *default_foliage_type)(ages_plugin_ctx* ctx, ages_terrain_foliage_type_desc* out);
    ages_result (AGES_CALL *default_foliage_sim)(ages_plugin_ctx* ctx, ages_terrain_foliage_sim_desc* out);

    /* MAIN. Registering a live id again replaces its data, or is ERR_STATE while
     * an instance uses it. asset_id 0 is invalid. */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, uint64_t asset_id, const ages_terrain_asset_desc* desc);
    /* MAIN: ERR_STATE while an instance uses it. */
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, uint64_t asset_id);

    /* MAIN: destroy also frees views, grass settings and foliage sets. */
    ages_result (AGES_CALL *terrain_create)(ages_plugin_ctx* ctx, const ages_terrain_desc* desc, ages_terrain_inst* out);
    ages_result (AGES_CALL *terrain_destroy)(ages_plugin_ctx* ctx, ages_terrain_inst terrain);
    /* READ */
    ages_result (AGES_CALL *terrain_info)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, ages_terrain_info* out);
    /* MAIN */
    ages_result (AGES_CALL *set_origin)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, const ages_vec3* origin);
    ages_result (AGES_CALL *set_lod_settings)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, const ages_terrain_lod_settings* lod);
    /* MAIN: count must equal the asset's layer_count. */
    ages_result (AGES_CALL *set_layers)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, const ages_terrain_layer_desc* layers, uint32_t count);
    /* READ: out holds components_x * components_y ages_terrain_component_bounds. */
    ages_result (AGES_CALL *component_bounds)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, const ages_view* out);

    /* MAIN */
    ages_result (AGES_CALL *view_create)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, const ages_terrain_view_desc* desc, ages_terrain_view* out);
    ages_result (AGES_CALL *view_destroy)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, ages_terrain_view view);

    /* RANGE over components: writes out_section_lod[begin..end), fractional,
     * in [0, lod_count - 1]. The array holds one float per component and is also
     * the shader's neighbour-LOD buffer. */
    ages_result (AGES_CALL *lod_range)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, const ages_terrain_view_params* params,
                                       uint32_t begin, uint32_t end, float* out_section_lod);
    /* READ: cull components and write one record per visible subsection, grouped
     * by LOD. section_lod is lod_range's full output. out_instances holds
     * ages_terrain_draw_instance (components * subsections^2 always suffices). */
    ages_result (AGES_CALL *build_draw_list)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, const ages_terrain_view_params* params,
                                             const float* section_lod, const ages_view* out_instances, ages_terrain_draw_list* out);
    /* RANGE over components: write the texels of components [begin, end) into a
     * whole atlas mip (count = width * height; stride 4, or 1 for VISIBILITY).
     * layer_group is used by WEIGHTS only. */
    ages_result (AGES_CALL *texels_range)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, int32_t kind, uint32_t mip,
                                          uint32_t layer_group, uint32_t begin, uint32_t end, const ages_view* out_texels);

    /* READ */
    ages_result (AGES_CALL *collision_info)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, uint32_t lod, ages_terrain_collision_info* out);
    /* RANGE over components. Component i writes samples_per_side^2 floats at
     * element i * samples_per_side^2 of out_heights (heights relative to origin,
     * rows along forward) and cells_per_side^2 bytes at i * cells_per_side^2 of
     * out_materials (dominant layer, UNPAINTED_MATERIAL or HOLE_MATERIAL).
     * out_materials may be null.
     * Sample (0, 0) of component (cx, cy) is at terrain-local
     * (cx * Q * spacing_right, cy * Q * spacing_forward), Q = quads_per_component. */
    ages_result (AGES_CALL *collision_range)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, uint32_t lod, uint32_t begin, uint32_t end,
                                             const ages_view* out_heights, const ages_view* out_materials);
    /* RANGE over points[]: LOD 0 surface under or over each world point. */
    ages_result (AGES_CALL *sample_range)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, const ages_vec3* points,
                                          uint32_t begin, uint32_t end, ages_terrain_sample* out);
    /* RANGE over rays[]: first front-face hit on solid cells. */
    ages_result (AGES_CALL *raycast_range)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, const ages_terrain_ray* rays,
                                           uint32_t begin, uint32_t end, ages_terrain_hit* out);

    /* MAIN */
    ages_result (AGES_CALL *edit_apply)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, const ages_terrain_brush* brush, ages_terrain_dirty* out);
    /* READ: copy a rectangle, row-major, tightly packed. */
    ages_result (AGES_CALL *region_read)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, int32_t kind, uint32_t layer,
                                         const ages_terrain_rect* rect, const ages_view* out);
    /* MAIN: write a rectangle (undo, import, replication). No renormalising. */
    ages_result (AGES_CALL *region_write)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, int32_t kind, uint32_t layer,
                                          const ages_terrain_rect* rect, const ages_cview* data, ages_terrain_dirty* out);
    /* MAIN: drop every edit and return to the asset's data. */
    ages_result (AGES_CALL *revert)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, ages_terrain_dirty* out);

    /* MAIN: replaces the list and empties every view's grass cells. */
    ages_result (AGES_CALL *grass_set_varieties)(ages_plugin_ctx* ctx, ages_terrain_inst terrain,
                                                 const ages_terrain_grass_variety* varieties, uint32_t count);
    /* MAIN: no instance is placed inside these boxes; cells rebuild. */
    ages_result (AGES_CALL *grass_set_exclusions)(ages_plugin_ctx* ctx, ages_terrain_inst terrain,
                                                  const ages_terrain_box* boxes, uint32_t count);
    /* READ */
    ages_result (AGES_CALL *grass_info)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, uint32_t variety, ages_terrain_grass_info* out);
    /* MAIN, per view per frame: cells to build (nearest first) and cells the host
     * must drop (out of range, or invalidated by an edit; a dropped cell that is
     * still in range is listed again in `build`). */
    ages_result (AGES_CALL *grass_update)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, ages_terrain_view view,
                                          const ages_terrain_grass_view* params,
                                          const ages_view* out_build, uint32_t* out_build_count,
                                          const ages_view* out_drop, uint32_t* out_drop_count);
    /* RANGE over cells[]: cell i writes up to stride transforms at
     * out_instances + i * stride and its count to out_counts[i]. stride must be
     * >= the largest max_per_cell of the varieties used. */
    ages_result (AGES_CALL *grass_build_range)(ages_plugin_ctx* ctx, ages_terrain_inst terrain, const ages_terrain_grass_cell* cells,
                                               uint32_t begin, uint32_t end, uint32_t stride,
                                               ages_transform* out_instances, uint32_t* out_counts);

    /* MAIN (offline; may use host->parallel_for, one range per unique tile).
     * out_count receives the number needed even on ERR_BUFFER_TOO_SMALL. */
    ages_result (AGES_CALL *foliage_simulate)(ages_plugin_ctx* ctx, const ages_terrain_foliage_type_desc* types, uint32_t type_count,
                                              const ages_terrain_foliage_sim_desc* sim,
                                              const ages_view* out_seeds, uint32_t* out_count);
    /* READ: tile the seeds over the region, resolve overlaps between tiles, snap
     * to the terrain and apply the placement filters. */
    ages_result (AGES_CALL *foliage_place)(ages_plugin_ctx* ctx, ages_terrain_inst terrain,
                                           const ages_terrain_foliage_type_desc* types, uint32_t type_count,
                                           const ages_cview* seeds, const ages_terrain_foliage_sim_desc* sim,
                                           const ages_terrain_foliage_region* region,
                                           const ages_view* out_instances, uint32_t* out_count);

    /* MAIN. cell_size > 0 is the culling grid. */
    ages_result (AGES_CALL *foliage_set_create)(ages_plugin_ctx* ctx, ages_terrain_inst terrain,
                                                const ages_terrain_foliage_type_desc* types, uint32_t type_count,
                                                float cell_size, ages_terrain_foliage_set* out);
    ages_result (AGES_CALL *foliage_set_destroy)(ages_plugin_ctx* ctx, ages_terrain_foliage_set set);
    /* MAIN: out_ids (uint32_t, one per instance) may be null. */
    ages_result (AGES_CALL *foliage_add)(ages_plugin_ctx* ctx, ages_terrain_foliage_set set, const ages_cview* instances, const ages_view* out_ids);
    /* MAIN: unknown ids are skipped. */
    ages_result (AGES_CALL *foliage_remove)(ages_plugin_ctx* ctx, ages_terrain_foliage_set set, const uint32_t* ids, uint32_t count);
    /* MAIN: horizontal distance; bit i of type_mask selects type i. */
    ages_result (AGES_CALL *foliage_remove_radius)(ages_plugin_ctx* ctx, ages_terrain_foliage_set set, const ages_vec3* center,
                                                   float radius, uint64_t type_mask, uint32_t* out_removed);
    /* READ */
    ages_result (AGES_CALL *foliage_set_info)(ages_plugin_ctx* ctx, ages_terrain_foliage_set set, ages_terrain_foliage_info* out);
    /* READ: every instance, grouped by cell in cell order (the order cull indices refer to). */
    ages_result (AGES_CALL *foliage_get)(ages_plugin_ctx* ctx, ages_terrain_foliage_set set, const ages_view* out_instances, uint32_t* out_count);
    /* RANGE over cells: cell i writes indices (into foliage_get order) at
     * out_indices + i * stride and its count to out_counts[i]. */
    ages_result (AGES_CALL *foliage_cull_range)(ages_plugin_ctx* ctx, ages_terrain_foliage_set set, const ages_terrain_view_params* params,
                                                uint32_t begin, uint32_t end, uint32_t stride,
                                                uint32_t* out_indices, uint32_t* out_counts);
} ages_terrain_api;
AGES_ASSERT_SIZE(ages_terrain_api, 8 + 41 * 8);

AGES_END_C

#endif /* AGES_TERRAIN_H */
