// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Public/Elements/*.h, Public/Elements/Metadata/PCGMetadataMathsOpElement.h,
//   Public/Elements/ControlFlow/PCGBranch.h, PCGSwitch.h, Public/Data/PCGDifferenceData.h, PCGUnionData.h,
//   PCGIntersectionData.h, Public/MeshSelectors/*.h, Public/InstanceDataPackers/PCGInstanceDataPackerByAttribute.h,
//   Public/Helpers/PCGWorldQueryHelpers.h, Public/PCGCommon.h; and
//   Engine/Plugins/PCGInterops/PCGGeometryScriptInterop/Source/PCGGeometryScriptInterop/Public/Elements/PCGMeshSampler.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ages_pcg_nodes.h - node kinds and their settings payloads for the graph blob
// (ages_pcg_graph.h). The settings mirror the UPROPERTY settings of the original
// node classes, rewritten as plain C structs under the AGES layout rule
// (ages_abi.h): fixed-width fields, explicit padding, no enums or bools.
//
// Conventions:
//  - "sel" fields are attribute selectors: string offsets into the graph's string
//    section (AGES_PCG_NONE = the node's default selector, usually "@Last").
//  - "name" fields are ages_name_id values (0 = none / default name).
//  - "flag" fields are uint32 0/1. Enumerations are uint32 with #defines.
//  - Lengths are host units. Defaults quoted from Unreal are in centimetres and
//    Z-up; editors convert them with space.meters_per_unit and space.up when they
//    create a node (e.g. extents 50 cm = 0.5 host units for a metre host).
//  - Directions default to -up / +up of the host, filled in by the editor.
//  - Each settings struct has a version macro. The library reads the first
//    min(settings_size, sizeof) bytes; missing trailing fields take their defaults.
//  - Kinds marked "no settings" use settings_size 0.
//  - Pins: each kind has a fixed pin set (labels below, AGES_PCG_LABEL_*); the
//    editor writes exactly those, plus optional OVERRIDE pins.
#ifndef AGES_PCG_NODES_H
#define AGES_PCG_NODES_H

#include "ages/ages_pcg_graph.h"

AGES_BEGIN_C

/* ---- pin labels (ages_name_id of these strings) ---------------------------- */
#define AGES_PCG_LABEL_IN              "In"
#define AGES_PCG_LABEL_OUT             "Out"
#define AGES_PCG_LABEL_SURFACE         "Surface"
#define AGES_PCG_LABEL_BOUNDING_SHAPE  "Bounding Shape"
#define AGES_PCG_LABEL_SPLINE          "Spline"
#define AGES_PCG_LABEL_VOLUME          "Volume"
#define AGES_PCG_LABEL_MESH            "Mesh"
#define AGES_PCG_LABEL_SOURCE          "Source"
#define AGES_PCG_LABEL_TARGET          "Target"
#define AGES_PCG_LABEL_DIFFERENCES     "Differences"
#define AGES_PCG_LABEL_PROJECTION      "Projection Target"
#define AGES_PCG_LABEL_FILTER          "Filter"
#define AGES_PCG_LABEL_INSIDE_FILTER   "Inside Filter"
#define AGES_PCG_LABEL_OUTSIDE_FILTER  "Outside Filter"
#define AGES_PCG_LABEL_OUTPUT_A        "Output A"
#define AGES_PCG_LABEL_OUTPUT_B        "Output B"
#define AGES_PCG_LABEL_DEFAULT         "Default"
#define AGES_PCG_LABEL_IN_A            "InA"
#define AGES_PCG_LABEL_IN_B            "InB"
#define AGES_PCG_LABEL_IN_C            "InC"
#define AGES_PCG_LABEL_OVERRIDES       "Overrides"

/* ---- node kinds ------------------------------------------------------------- */
/* Graph I/O, data, structure */
#define AGES_PCG_NODE_INPUT                100 /* no settings. OUT: "In" (generator box as VOLUME), "Sources" reserved */
#define AGES_PCG_NODE_OUTPUT               101 /* no settings. IN: "In" (ANY); data returned by subgraphs */
#define AGES_PCG_NODE_GET_SOURCES          102 /* OUT: "Out" */
#define AGES_PCG_NODE_GET_PARAM            103 /* OUT: "Out" (PARAM) */
#define AGES_PCG_NODE_CREATE_POINTS        104 /* OUT: "Out" (POINT) */
#define AGES_PCG_NODE_CREATE_POINTS_GRID   105 /* OUT: "Out" (POINT) */
#define AGES_PCG_NODE_CREATE_ATTRIBUTE     106 /* IN: "In" (optional); OUT: "Out" */
#define AGES_PCG_NODE_MERGE                107 /* IN: "In" (POINT, multi); OUT: "Out" (POINT) */
#define AGES_PCG_NODE_ADD_TAGS             108 /* IN/OUT: "In"/"Out" */
#define AGES_PCG_NODE_FILTER_BY_TAG        109 /* IN: "In"; OUT: "Inside Filter", "Outside Filter" */
#define AGES_PCG_NODE_REROUTE              110 /* no settings; removed by the compiler */
#define AGES_PCG_NODE_SUBGRAPH             111 /* pins mirror the subgraph's INPUT/OUTPUT pins */
#define AGES_PCG_NODE_GRID_SIZE            112 /* IN/OUT: "In"/"Out"; sets the hierarchical grid downstream */
/* Samplers */
#define AGES_PCG_NODE_SURFACE_SAMPLER      200 /* IN: "Surface" (SURFACE, required), "Bounding Shape" (SPATIAL); OUT: "Out" */
#define AGES_PCG_NODE_SPLINE_SAMPLER       201 /* IN: "Spline" (CURVE, required), "Bounding Shape"; OUT: "Out" */
#define AGES_PCG_NODE_VOLUME_SAMPLER       202 /* IN: "Volume" (SPATIAL, required), "Bounding Shape"; OUT: "Out" */
#define AGES_PCG_NODE_MESH_SAMPLER         203 /* IN: "Mesh" (MESH, required); OUT: "Out" */
/* Spatial operations (produce lazy COMPOSITE data unless collapsed) */
#define AGES_PCG_NODE_PROJECTION           300 /* IN: "In", "Projection Target"; OUT: "Out" */
#define AGES_PCG_NODE_DIFFERENCE           301 /* IN: "Source", "Differences"; OUT: "Out" */
#define AGES_PCG_NODE_INTERSECTION         302 /* IN: "In" (multi); OUT: "Out" */
#define AGES_PCG_NODE_UNION                303 /* IN: "In" (multi); OUT: "Out" */
#define AGES_PCG_NODE_WORLD_RAYCAST        304 /* IN: "In" (POINT); OUT: "Out" (POINT). Host queries */
#define AGES_PCG_NODE_WORLD_RAY_HIT        305 /* OUT: "Out" (HOST_SURFACE). Host queries when sampled */
/* Point operations */
#define AGES_PCG_NODE_TRANSFORM_POINTS     400
#define AGES_PCG_NODE_DENSITY_FILTER       401
#define AGES_PCG_NODE_DENSITY_REMAP        402
#define AGES_PCG_NODE_SELF_PRUNING         403
#define AGES_PCG_NODE_BOUNDS_MODIFIER      404
#define AGES_PCG_NODE_EXTENTS_MODIFIER     405
#define AGES_PCG_NODE_COPY_POINTS          406 /* IN: "Source", "Target"; OUT: "Out" */
#define AGES_PCG_NODE_DISTANCE             407 /* IN: "Source", "Target"; OUT: "Out" */
#define AGES_PCG_NODE_SELECT_POINTS        408
#define AGES_PCG_NODE_SPATIAL_NOISE        409
#define AGES_PCG_NODE_NORMAL_TO_DENSITY    410
#define AGES_PCG_NODE_GENERATE_SEED        411
#define AGES_PCG_NODE_MUTATE_SEED          412 /* no settings */
/* Attributes */
#define AGES_PCG_NODE_ATTRIBUTE_NOISE      500
#define AGES_PCG_NODE_ATTRIBUTE_FILTER     501 /* IN: "In", "Filter"; OUT: "Inside Filter", "Outside Filter" */
#define AGES_PCG_NODE_ATTRIBUTE_FILTER_RANGE 502 /* as ATTRIBUTE_FILTER, with min/max thresholds */
#define AGES_PCG_NODE_METADATA_MATHS       503 /* IN: "InA", "InB", "InC"; OUT: "Out" */
/* Control flow (dynamic branch culling) */
#define AGES_PCG_NODE_BRANCH               600 /* IN: "In"; OUT: "Output A", "Output B" */
#define AGES_PCG_NODE_SWITCH               601 /* IN: "In"; OUT: one pin per option + "Default" */
/* Spawners (emit spawn batches; OUT "Out" passes points through with the out attribute) */
#define AGES_PCG_NODE_MESH_SPAWNER         700
#define AGES_PCG_NODE_PREFAB_SPAWNER       701
#define AGES_PCG_NODE_DEBUG                702 /* emits a DEBUG batch; passes data through */

/* Point-op nodes (400-412, 500, 702) have IN: "In" (POINT or SPATIAL, converted to
 * points), OUT: "Out", unless listed otherwise above. */

/* ---- shared enumerations ----------------------------------------------------- */
#define AGES_PCG_SPACE_WORLD     0 /* coordinates are world */
#define AGES_PCG_SPACE_GENERATOR 1 /* relative to the generator transform */
#define AGES_PCG_SPACE_CELL      2 /* relative to the cell being generated */

#define AGES_PCG_STRMATCH_EQUAL     0
#define AGES_PCG_STRMATCH_SUBSTRING 1
#define AGES_PCG_STRMATCH_MATCHES   2 /* wildcard match */

/* Metadata merge operation (projection attribute merge). */
#define AGES_PCG_MDOP_MIN          0
#define AGES_PCG_MDOP_MAX          1
#define AGES_PCG_MDOP_SUB          2
#define AGES_PCG_MDOP_ADD          3
#define AGES_PCG_MDOP_MUL          4
#define AGES_PCG_MDOP_DIV          5
#define AGES_PCG_MDOP_SOURCE_VALUE 6
#define AGES_PCG_MDOP_TARGET_VALUE 7

/* A typed constant stored in the settings section (output layout; STRING = uint32 string offset). */
typedef struct ages_pcg_constant {
    uint64_t offset;           /* into the settings section */
    int32_t  type;             /* AGES_PCG_ATTR_* */
    uint32_t _pad0;
} ages_pcg_constant;
AGES_ASSERT_SIZE(ages_pcg_constant, 16);

/* ---- I/O, data, structure ------------------------------------------------------ */
#define AGES_PCG_TAGS_ALL  0 /* source must carry every listed tag */
#define AGES_PCG_TAGS_ANY  1
#define AGES_PCG_TAGS_NONE 2 /* tags ignored */
#define AGES_PCG_GETSRC_PER_SOURCE   0 /* one data item per source */
#define AGES_PCG_GETSRC_MERGE_POINTS 1 /* POINT sources merged into one item */

#define AGES_PCG_GET_SOURCES_VERSION 1u
typedef struct ages_pcg_get_sources_settings { /* behaviour of "Get Actor Data" by tag, our own shape */
    uint32_t kind_mask;        /* AGES_PCG_DATA_* to return (default: SPATIAL) */
    uint32_t tag_mode;         /* AGES_PCG_TAGS_* */
    uint32_t tag_count;
    uint32_t tags[AGES_PCG_MAX_SOURCE_TAGS];  /* name ids */
    uint32_t output_mode;      /* AGES_PCG_GETSRC_* */
} ages_pcg_get_sources_settings;
AGES_ASSERT_SIZE(ages_pcg_get_sources_settings, 48);

#define AGES_PCG_GET_PARAM_VERSION 1u
typedef struct ages_pcg_get_param_settings {
    uint32_t param_name;       /* graph parameter name id */
    uint32_t output_name;      /* attribute name in the output set; 0 = param name */
} ages_pcg_get_param_settings;
AGES_ASSERT_SIZE(ages_pcg_get_param_settings, 8);

#define AGES_PCG_CREATE_POINTS_VERSION 1u
typedef struct ages_pcg_create_points_settings {
    uint64_t points_offset;    /* ages_pcg_point[point_count] in the settings section */
    uint32_t point_count;
    uint32_t coordinate_space; /* AGES_PCG_SPACE_*; default WORLD */
    uint32_t cull_outside_volume; /* flag; default 0 */
    uint32_t _pad0;
} ages_pcg_create_points_settings;
AGES_ASSERT_SIZE(ages_pcg_create_points_settings, 24);

#define AGES_PCG_POINTPOS_CELL_CENTER  0
#define AGES_PCG_POINTPOS_CELL_CORNERS 1
#define AGES_PCG_CREATE_POINTS_GRID_VERSION 1u
typedef struct ages_pcg_create_points_grid_settings {
    ages_pcg_dvec3 grid_extents; /* default (500, 500, 50) cm, (right, forward, up) */
    ages_pcg_dvec3 cell_size;    /* default (100, 100, 100) cm */
    float    point_steepness;    /* default 0.5 */
    uint32_t coordinate_space;   /* default WORLD */
    uint32_t set_points_bounds;  /* flag; default 1 */
    uint32_t cull_outside_volume;/* flag; default 0 */
    uint32_t point_position;     /* AGES_PCG_POINTPOS_*; default CELL_CENTER */
    uint32_t _pad0;
} ages_pcg_create_points_grid_settings;
AGES_ASSERT_SIZE(ages_pcg_create_points_grid_settings, 72);

#define AGES_PCG_CREATE_ATTRIBUTE_VERSION 1u
typedef struct ages_pcg_create_attribute_settings {
    ages_pcg_constant value;
    uint32_t output_name;      /* attribute name */
    int32_t  domain;           /* AGES_PCG_DOMAIN_*; ELEMENTS sets it on every point of the input */
} ages_pcg_create_attribute_settings;
AGES_ASSERT_SIZE(ages_pcg_create_attribute_settings, 24);

#define AGES_PCG_MERGE_VERSION 1u
typedef struct ages_pcg_merge_settings {
    uint32_t merge_attributes; /* flag; default 1 */
    uint32_t _pad0;
} ages_pcg_merge_settings;
AGES_ASSERT_SIZE(ages_pcg_merge_settings, 8);

#define AGES_PCG_ADD_TAGS_VERSION 1u
typedef struct ages_pcg_add_tags_settings {
    uint32_t tags;             /* string: comma-separated tags ("Name" or "Name:Value") */
    uint32_t prefix;           /* string */
    uint32_t suffix;           /* string */
    uint32_t tokenize_on_whitespace; /* flag */
} ages_pcg_add_tags_settings;
AGES_ASSERT_SIZE(ages_pcg_add_tags_settings, 16);

#define AGES_PCG_TAGFILTER_KEEP_TAGGED   0
#define AGES_PCG_TAGFILTER_REMOVE_TAGGED 1
#define AGES_PCG_FILTER_BY_TAG_VERSION 1u
typedef struct ages_pcg_filter_by_tag_settings {
    uint32_t operation;        /* AGES_PCG_TAGFILTER_* */
    uint32_t match;            /* AGES_PCG_STRMATCH_* */
    uint32_t tags;             /* string, comma-separated */
    uint32_t tokenize_on_whitespace;
} ages_pcg_filter_by_tag_settings;
AGES_ASSERT_SIZE(ages_pcg_filter_by_tag_settings, 16);

#define AGES_PCG_SUBGRAPH_DYNAMIC 1u /* resolve and run at execution time (recursion allowed) */
#define AGES_PCG_SUBGRAPH_VERSION 1u
typedef struct ages_pcg_subgraph_settings {
    uint64_t graph_asset_id;   /* host asset id of the subgraph */
    uint32_t flags;            /* AGES_PCG_SUBGRAPH_* */
    uint32_t _pad0;
} ages_pcg_subgraph_settings;
AGES_ASSERT_SIZE(ages_pcg_subgraph_settings, 16);

#define AGES_PCG_GRID_SIZE_VERSION 1u
typedef struct ages_pcg_grid_size_settings {
    uint32_t grid_m;           /* power of two 4..4194304 metres, or AGES_PCG_GRID_UNBOUNDED; default 256 */
    uint32_t _pad0;
} ages_pcg_grid_size_settings;
AGES_ASSERT_SIZE(ages_pcg_grid_size_settings, 8);

/* ---- samplers ------------------------------------------------------------------ */
#define AGES_PCG_SURFACE_SAMPLER_VERSION 1u
typedef struct ages_pcg_surface_sampler_settings {
    ages_pcg_dvec3 point_extents;     /* default (50, 50, 50) cm */
    float    points_per_square_meter; /* default 0.1 */
    float    looseness;               /* default 1 */
    uint32_t unbounded;               /* flag; default 0 */
    uint32_t apply_density_to_points; /* flag; default 1 */
    float    point_steepness;         /* default 1 for new nodes */
    uint32_t keep_zero_density_points;/* flag; default 0 (debug) */
    uint32_t use_legacy_grid;         /* flag; default 0 */
    uint32_t _pad0;
} ages_pcg_surface_sampler_settings;
AGES_ASSERT_SIZE(ages_pcg_surface_sampler_settings, 56);

#define AGES_PCG_SPLINE_DIM_ON_SPLINE     0
#define AGES_PCG_SPLINE_DIM_ON_HORIZONTAL 1
#define AGES_PCG_SPLINE_DIM_ON_VERTICAL   2
#define AGES_PCG_SPLINE_DIM_ON_VOLUME     3
#define AGES_PCG_SPLINE_DIM_ON_INTERIOR   4
#define AGES_PCG_SPLINE_MODE_SUBDIVISION  0
#define AGES_PCG_SPLINE_MODE_DISTANCE     1
#define AGES_PCG_SPLINE_MODE_NUM_SAMPLES  2
#define AGES_PCG_SPLINE_FILL_FILL         0
#define AGES_PCG_SPLINE_FILL_EDGES_ONLY   1
#define AGES_PCG_SPLINE_ORIENT_UNIFORM          0
#define AGES_PCG_SPLINE_ORIENT_FOLLOW_CURVATURE 1
#define AGES_PCG_SPLINE_SEED_FROM_POSITION 0
#define AGES_PCG_SPLINE_SEED_FROM_INDEX    1
/* compute_flags: which extra attributes to write */
#define AGES_PCG_SPLINE_OUT_DIRECTION_DELTA 1u
#define AGES_PCG_SPLINE_OUT_CURVATURE       2u
#define AGES_PCG_SPLINE_OUT_SEGMENT_INDEX   4u
#define AGES_PCG_SPLINE_OUT_SUBSEGMENT      8u
#define AGES_PCG_SPLINE_OUT_TANGENTS        16u
#define AGES_PCG_SPLINE_OUT_ALPHA           32u
#define AGES_PCG_SPLINE_OUT_DISTANCE        64u
#define AGES_PCG_SPLINE_OUT_INPUT_KEY       128u

#define AGES_PCG_SPLINE_SAMPLER_VERSION 1u
typedef struct ages_pcg_spline_sampler_settings {
    uint64_t falloff_curve_offset;     /* interior density falloff: float[2][keys] (time, value), linear; 0 keys = none */
    uint32_t falloff_curve_keys;
    uint32_t dimension;                /* AGES_PCG_SPLINE_DIM_*; default ON_SPLINE */
    uint32_t mode;                     /* AGES_PCG_SPLINE_MODE_*; default SUBDIVISION */
    uint32_t fill;                     /* AGES_PCG_SPLINE_FILL_*; default FILL */
    int32_t  subdivisions_per_segment; /* default 1 */
    float    distance_increment;       /* default 100 cm */
    int32_t  num_samples;              /* default 8 */
    int32_t  num_planar_subdivisions;  /* default 8 */
    int32_t  num_height_subdivisions;  /* default 8 */
    float    start_offset;             /* default 0 */
    float    end_offset;               /* default 0 */
    float    max_random_offset_normalized; /* default 0 */
    uint32_t fit_to_curve;             /* flag; default 0 */
    float    interior_sample_spacing;  /* default 100 cm */
    float    interior_border_sample_spacing; /* default 100 cm */
    uint32_t treat_spline_as_polyline; /* flag; default 0 */
    uint32_t interior_orientation;     /* AGES_PCG_SPLINE_ORIENT_*; default UNIFORM */
    uint32_t project_onto_surface;     /* flag; default 0 */
    uint32_t compute_flags;            /* AGES_PCG_SPLINE_OUT_*; default 0 */
    uint32_t direction_delta_name;     /* default "NextDirectionDelta" */
    uint32_t curvature_name;           /* default "Curvature" */
    uint32_t segment_index_name;       /* default "SegmentIndex" */
    uint32_t subsegment_index_name;    /* default "SubsegmentIndex" */
    uint32_t arrive_tangent_name;      /* default "ArriveTangent" */
    uint32_t leave_tangent_name;       /* default "LeaveTangent" */
    uint32_t alpha_name;               /* default "Alpha" */
    uint32_t distance_name;            /* default "Distance" */
    uint32_t input_key_name;           /* default "InputKey" */
    uint32_t unbounded;                /* flag; default 0 */
    float    point_steepness;          /* default 1 for new nodes */
    uint32_t seeding_mode;             /* AGES_PCG_SPLINE_SEED_*; default FROM_POSITION */
    uint32_t seed_from_local_position; /* flag; default 0 */
    uint32_t seed_from_2d_position;    /* flag; default 0 */
} ages_pcg_spline_sampler_settings;
AGES_ASSERT_SIZE(ages_pcg_spline_sampler_settings, 144);

#define AGES_PCG_VOLUME_SAMPLER_VERSION 1u
typedef struct ages_pcg_volume_sampler_settings {
    ages_pcg_dvec3 voxel_size;         /* default (100, 100, 100) cm */
    uint32_t unbounded;                /* flag; default 0 */
    float    point_steepness;          /* default 1 for new nodes */
} ages_pcg_volume_sampler_settings;
AGES_ASSERT_SIZE(ages_pcg_volume_sampler_settings, 32);

#define AGES_PCG_MESHSAMPLE_ONE_PER_TRIANGLE 0
#define AGES_PCG_MESHSAMPLE_ONE_PER_VERTEX   1
#define AGES_PCG_MESHSAMPLE_POISSON          2 /* reserved (milestone 3) */
#define AGES_PCG_MESHSAMPLE_COLOR_AS_DENSITY 1u
#define AGES_PCG_MESHSAMPLE_EXTRACT_UV       2u
#define AGES_PCG_MESHSAMPLE_TRIANGLE_IDS     4u
#define AGES_PCG_MESH_SAMPLER_VERSION 1u
typedef struct ages_pcg_mesh_sampler_settings {
    uint32_t method;                   /* AGES_PCG_MESHSAMPLE_*; default ONE_PER_TRIANGLE */
    uint32_t flags;                    /* AGES_PCG_MESHSAMPLE_* flags */
    uint32_t color_channel;            /* 0 R, 1 G, 2 B, 3 A */
    int32_t  uv_channel;               /* default 0 (uv0 only in v1) */
    float    point_steepness;          /* default 1 for new nodes */
    uint32_t uv_name;                  /* default "UV" */
    uint32_t triangle_id_name;         /* default "TriangleId" */
    uint32_t _pad0;
} ages_pcg_mesh_sampler_settings;
AGES_ASSERT_SIZE(ages_pcg_mesh_sampler_settings, 32);

/* ---- spatial operations ---------------------------------------------------------- */
#define AGES_PCG_COLORBLEND_SOURCE   0
#define AGES_PCG_COLORBLEND_TARGET   1
#define AGES_PCG_COLORBLEND_ADD      2
#define AGES_PCG_COLORBLEND_SUBTRACT 3
#define AGES_PCG_COLORBLEND_MULTIPLY 4
#define AGES_PCG_ATTRLIST_EXCLUDE 0
#define AGES_PCG_ATTRLIST_INCLUDE 1
#define AGES_PCG_TAGMERGE_SOURCE 0
#define AGES_PCG_TAGMERGE_TARGET 1
#define AGES_PCG_TAGMERGE_BOTH   2

#define AGES_PCG_PROJECTION_VERSION 1u
typedef struct ages_pcg_projection_settings {
    uint32_t project_positions;        /* flag; default 1 */
    uint32_t project_rotations;        /* flag; default 1 */
    uint32_t project_scales;           /* flag; default 0 */
    uint32_t color_blend;              /* AGES_PCG_COLORBLEND_*; default SOURCE */
    uint32_t attribute_list;           /* string, comma-separated; default "" */
    uint32_t attribute_mode;           /* AGES_PCG_ATTRLIST_*; default EXCLUDE */
    uint32_t attribute_merge;          /* AGES_PCG_MDOP_*; default TARGET_VALUE */
    uint32_t tag_merge;                /* AGES_PCG_TAGMERGE_*; default SOURCE */
    uint32_t force_collapse_to_point;  /* flag; default 0 */
    uint32_t keep_zero_density_points; /* flag; default 0 */
} ages_pcg_projection_settings;
AGES_ASSERT_SIZE(ages_pcg_projection_settings, 40);

#define AGES_PCG_DIFFDENS_MINIMUM             0
#define AGES_PCG_DIFFDENS_CLAMPED_SUBTRACTION 1
#define AGES_PCG_DIFFDENS_BINARY              2
#define AGES_PCG_DIFFMODE_INFERRED   0
#define AGES_PCG_DIFFMODE_CONTINUOUS 1
#define AGES_PCG_DIFFMODE_DISCRETE   2
#define AGES_PCG_DIFFERENCE_VERSION 1u
typedef struct ages_pcg_difference_settings {
    uint32_t density_function;         /* AGES_PCG_DIFFDENS_*; default MINIMUM */
    uint32_t mode;                     /* AGES_PCG_DIFFMODE_*; default INFERRED */
    uint32_t diff_attributes;          /* flag; default 1 */
    uint32_t keep_zero_density_points; /* flag; default 0 */
} ages_pcg_difference_settings;
AGES_ASSERT_SIZE(ages_pcg_difference_settings, 16);

#define AGES_PCG_INTERDENS_MULTIPLY 0
#define AGES_PCG_INTERDENS_MINIMUM  1
#define AGES_PCG_INTERSECTION_VERSION 1u
typedef struct ages_pcg_intersection_settings {
    uint32_t density_function;         /* AGES_PCG_INTERDENS_*; default MULTIPLY */
    uint32_t keep_zero_density_points; /* flag; default 0 */
} ages_pcg_intersection_settings;
AGES_ASSERT_SIZE(ages_pcg_intersection_settings, 8);

#define AGES_PCG_UNION_LEFT_TO_RIGHT 0
#define AGES_PCG_UNION_RIGHT_TO_LEFT 1
#define AGES_PCG_UNION_KEEP_ALL      2
#define AGES_PCG_UNIONDENS_MAXIMUM          0
#define AGES_PCG_UNIONDENS_CLAMPED_ADDITION 1
#define AGES_PCG_UNIONDENS_BINARY           2
#define AGES_PCG_UNION_VERSION 1u
typedef struct ages_pcg_union_settings {
    uint32_t type;                     /* AGES_PCG_UNION_*; default LEFT_TO_RIGHT */
    uint32_t density_function;         /* AGES_PCG_UNIONDENS_*; default MAXIMUM */
} ages_pcg_union_settings;
AGES_ASSERT_SIZE(ages_pcg_union_settings, 8);

#define AGES_PCG_RAYMODE_INFINITE               0
#define AGES_PCG_RAYMODE_SCALED_VECTOR          1
#define AGES_PCG_RAYMODE_NORMALIZED_WITH_LENGTH 2
#define AGES_PCG_RAYMODE_SEGMENTS               3
#define AGES_PCG_WORLD_RAYCAST_VERSION 1u
typedef struct ages_pcg_world_raycast_settings {
    ages_pcg_dvec3 ray_direction;      /* default -up */
    double   ray_length;               /* default 100000 cm */
    uint32_t raycast_mode;             /* AGES_PCG_RAYMODE_*; default INFINITE */
    uint32_t origin_sel;               /* default "$Position" */
    uint32_t override_ray_directions;  /* flag; default 0 */
    uint32_t ray_direction_sel;
    uint32_t end_point_sel;            /* SEGMENTS mode */
    uint32_t override_ray_lengths;     /* flag; default 0 */
    uint32_t ray_length_sel;
    uint32_t keep_original_point_on_miss; /* flag; default 0 */
    uint32_t unbounded;                /* flag; default 0 */
    uint32_t layer_mask;               /* host collision layers; default all */
    uint32_t query_flags;              /* AGES_PCG_QUERY_* flags */
    uint32_t hit_object_name;          /* ASSET attribute for the hit object id; 0 = none */
    uint32_t apply_hit_normal;         /* flag: orient points to the hit normal; default 1 */
    uint32_t _pad0;
} ages_pcg_world_raycast_settings;
AGES_ASSERT_SIZE(ages_pcg_world_raycast_settings, 88);

#define AGES_PCG_WORLD_RAY_HIT_VERSION 1u
typedef struct ages_pcg_world_ray_hit_settings {
    ages_pcg_dvec3 ray_direction;      /* default -up; the surface is hit along this */
    double   ray_length;               /* default 100000 cm */
    uint32_t layer_mask;
    uint32_t query_flags;
    uint32_t hit_object_name;          /* 0 = none */
    uint32_t _pad0;
} ages_pcg_world_ray_hit_settings;
AGES_ASSERT_SIZE(ages_pcg_world_ray_hit_settings, 48);

/* ---- point operations ------------------------------------------------------------- */
#define AGES_PCG_TRANSFORM_POINTS_VERSION 1u
typedef struct ages_pcg_transform_points_settings {
    ages_pcg_dvec3 offset_min;         /* default 0 */
    ages_pcg_dvec3 offset_max;         /* default 0 */
    ages_pcg_dvec3 rotation_min;       /* euler degrees (pitch, yaw, roll); default 0 */
    ages_pcg_dvec3 rotation_max;       /* default 0 */
    ages_pcg_dvec3 scale_min;          /* default 1 */
    ages_pcg_dvec3 scale_max;          /* default 1 */
    uint32_t apply_to_attribute;       /* flag; default 0 */
    uint32_t attribute_name;           /* TRANSFORM attribute; 0 = last */
    uint32_t absolute_offset;          /* flag; default 0 */
    uint32_t absolute_rotation;        /* flag; default 0 */
    uint32_t absolute_scale;           /* flag; default 0 */
    uint32_t uniform_scale;            /* flag; default 1 */
    uint32_t recompute_seed;           /* flag; default 0 */
    uint32_t _pad0;
} ages_pcg_transform_points_settings;
AGES_ASSERT_SIZE(ages_pcg_transform_points_settings, 176);

#define AGES_PCG_DENSITY_FILTER_VERSION 1u
typedef struct ages_pcg_density_filter_settings {
    float    lower_bound;              /* default 0.5 */
    float    upper_bound;              /* default 1 */
    uint32_t invert_filter;            /* flag; default 0 */
    uint32_t normalize_output_density; /* flag; default 0 */
    uint32_t keep_zero_density_points; /* flag; default 0 */
    uint32_t _pad0;
} ages_pcg_density_filter_settings;
AGES_ASSERT_SIZE(ages_pcg_density_filter_settings, 24);

#define AGES_PCG_DENSITY_REMAP_VERSION 1u
typedef struct ages_pcg_density_remap_settings {
    float    in_range_min;             /* default 0 */
    float    in_range_max;             /* default 1 */
    float    out_range_min;            /* default 0 */
    float    out_range_max;            /* default 1 */
    uint32_t exclude_values_outside_input_range; /* flag; default 0 */
    uint32_t _pad0;
} ages_pcg_density_remap_settings;
AGES_ASSERT_SIZE(ages_pcg_density_remap_settings, 24);

#define AGES_PCG_PRUNE_LARGE_TO_SMALL    0
#define AGES_PCG_PRUNE_SMALL_TO_LARGE    1
#define AGES_PCG_PRUNE_ALL_EQUAL         2
#define AGES_PCG_PRUNE_NONE              3
#define AGES_PCG_PRUNE_REMOVE_DUPLICATES 4
#define AGES_PCG_SELF_PRUNING_VERSION 1u
typedef struct ages_pcg_self_pruning_settings {
    uint32_t pruning_type;             /* AGES_PCG_PRUNE_*; default LARGE_TO_SMALL */
    uint32_t comparison_sel;           /* default "$Extents" */
    float    radius_similarity_factor; /* default 0.25 */
    uint32_t randomized_pruning;       /* flag; default 1 */
    uint32_t use_collision;            /* reserved: must be 0 in v1 (collision pruning needs host physics) */
    uint32_t _pad0;
} ages_pcg_self_pruning_settings;
AGES_ASSERT_SIZE(ages_pcg_self_pruning_settings, 24);

#define AGES_PCG_BOUNDSMOD_SET       0
#define AGES_PCG_BOUNDSMOD_INTERSECT 1
#define AGES_PCG_BOUNDSMOD_INCLUDE   2
#define AGES_PCG_BOUNDSMOD_TRANSLATE 3
#define AGES_PCG_BOUNDSMOD_SCALE     4
#define AGES_PCG_BOUNDS_MODIFIER_VERSION 1u
typedef struct ages_pcg_bounds_modifier_settings {
    ages_pcg_dvec3 bounds_min;         /* default (1, 1, 1) */
    ages_pcg_dvec3 bounds_max;         /* default (1, 1, 1) */
    uint32_t mode;                     /* AGES_PCG_BOUNDSMOD_*; default SCALE */
    uint32_t affect_steepness;         /* flag; default 0 */
    float    steepness;                /* default 1 */
    uint32_t _pad0;
} ages_pcg_bounds_modifier_settings;
AGES_ASSERT_SIZE(ages_pcg_bounds_modifier_settings, 64);

#define AGES_PCG_EXTMOD_SET      0
#define AGES_PCG_EXTMOD_MINIMUM  1
#define AGES_PCG_EXTMOD_MAXIMUM  2
#define AGES_PCG_EXTMOD_ADD      3
#define AGES_PCG_EXTMOD_MULTIPLY 4
#define AGES_PCG_EXTENTS_MODIFIER_VERSION 1u
typedef struct ages_pcg_extents_modifier_settings {
    ages_pcg_dvec3 extents;            /* default (1, 1, 1) */
    uint32_t mode;                     /* AGES_PCG_EXTMOD_*; default SET */
    uint32_t _pad0;
} ages_pcg_extents_modifier_settings;
AGES_ASSERT_SIZE(ages_pcg_extents_modifier_settings, 32);

#define AGES_PCG_INHERIT_RELATIVE 0
#define AGES_PCG_INHERIT_SOURCE   1
#define AGES_PCG_INHERIT_TARGET   2
#define AGES_PCG_ATTRINHERIT_SOURCE_FIRST 0
#define AGES_PCG_ATTRINHERIT_TARGET_FIRST 1
#define AGES_PCG_ATTRINHERIT_SOURCE_ONLY  2
#define AGES_PCG_ATTRINHERIT_TARGET_ONLY  3
#define AGES_PCG_ATTRINHERIT_NONE         4
#define AGES_PCG_TAGINHERIT_BOTH   0
#define AGES_PCG_TAGINHERIT_SOURCE 1
#define AGES_PCG_TAGINHERIT_TARGET 2
#define AGES_PCG_COPY_POINTS_VERSION 1u
typedef struct ages_pcg_copy_points_settings {
    uint32_t rotation_inheritance;     /* AGES_PCG_INHERIT_*; default RELATIVE */
    uint32_t apply_target_rotation_to_positions; /* flag; default 1 */
    uint32_t scale_inheritance;        /* default RELATIVE */
    uint32_t apply_target_scale_to_positions;    /* flag; default 1 */
    uint32_t color_inheritance;        /* default RELATIVE */
    uint32_t seed_inheritance;         /* default RELATIVE */
    uint32_t attribute_inheritance;    /* AGES_PCG_ATTRINHERIT_*; default SOURCE_FIRST */
    uint32_t tag_inheritance;          /* AGES_PCG_TAGINHERIT_*; default BOTH */
    uint32_t copy_each_source_on_every_target; /* flag; default 1 */
    uint32_t match_based_on_attribute; /* flag; default 0 */
    uint32_t match_attribute;          /* name */
    uint32_t _pad0;
} ages_pcg_copy_points_settings;
AGES_ASSERT_SIZE(ages_pcg_copy_points_settings, 48);

#define AGES_PCG_DISTSHAPE_SPHERE_BOUNDS 0
#define AGES_PCG_DISTSHAPE_BOX_BOUNDS    1
#define AGES_PCG_DISTSHAPE_CENTER        2
#define AGES_PCG_DISTANCE_VERSION 1u
typedef struct ages_pcg_distance_settings {
    double   maximum_distance;         /* default 20000 cm */
    uint32_t output_to_attribute;      /* flag; default 1 */
    uint32_t output_sel;               /* default "Distance" */
    uint32_t output_distance_vector;   /* flag; default 0 */
    uint32_t set_density;              /* flag; default 0 */
    uint32_t source_shape;             /* AGES_PCG_DISTSHAPE_*; default SPHERE_BOUNDS */
    uint32_t target_shape;             /* default SPHERE_BOUNDS */
    uint32_t check_source_against_respective_target; /* flag; default 0 */
    uint32_t _pad0;
} ages_pcg_distance_settings;
AGES_ASSERT_SIZE(ages_pcg_distance_settings, 40);

#define AGES_PCG_SELECT_POINTS_VERSION 1u
typedef struct ages_pcg_select_points_settings {
    float    ratio;                    /* default 0.1 */
    uint32_t keep_zero_density_points; /* flag; default 0 */
} ages_pcg_select_points_settings;
AGES_ASSERT_SIZE(ages_pcg_select_points_settings, 8);

#define AGES_PCG_NOISE_PERLIN_2D     0
#define AGES_PCG_NOISE_CAUSTIC_2D    1
#define AGES_PCG_NOISE_VORONOI_2D    2
#define AGES_PCG_NOISE_FBM_2D        3
#define AGES_PCG_NOISE_EDGE_MASK_2D  4
#define AGES_PCG_NOISEMASK_PERLIN  0
#define AGES_PCG_NOISEMASK_CAUSTIC 1
#define AGES_PCG_NOISEMASK_FBM     2
#define AGES_PCG_SPATIAL_NOISE_VERSION 1u
typedef struct ages_pcg_spatial_noise_settings { /* 2D noises run in the (right, forward) plane */
    ages_pcg_dtransform transform;     /* noise space; default identity */
    ages_pcg_dvec3 random_offset;      /* default (100000, 100000, 100000) */
    double   voronoi_cell_randomness;  /* default 1 */
    uint32_t mode;                     /* AGES_PCG_NOISE_*; default PERLIN_2D */
    uint32_t edge_mask_mode;           /* AGES_PCG_NOISEMASK_*; default PERLIN */
    int32_t  iterations;               /* default 4 */
    uint32_t tiling;                   /* flag; default 0 */
    float    brightness;               /* default 0 */
    float    contrast;                 /* default 1 */
    uint32_t value_target_sel;         /* default "$Density" */
    uint32_t voronoi_cell_id_sel;      /* default none */
    uint32_t voronoi_orient_samples_to_cell_edge; /* flag; default 0 */
    int32_t  tiled_voronoi_resolution; /* default 8 */
    int32_t  tiled_voronoi_edge_blend_cell_count; /* default 2 */
    float    edge_blend_distance;      /* default 1 */
    float    edge_blend_curve_offset;  /* default 1 */
    float    edge_blend_curve_intensity; /* default 1 */
    uint32_t force_no_use_seed;        /* flag; default 0 */
    uint32_t _pad0;
} ages_pcg_spatial_noise_settings;
AGES_ASSERT_SIZE(ages_pcg_spatial_noise_settings, 176);

#define AGES_PCG_N2D_SET      0
#define AGES_PCG_N2D_MINIMUM  1
#define AGES_PCG_N2D_MAXIMUM  2
#define AGES_PCG_N2D_ADD      3
#define AGES_PCG_N2D_SUBTRACT 4
#define AGES_PCG_N2D_MULTIPLY 5
#define AGES_PCG_N2D_DIVIDE   6
#define AGES_PCG_NORMAL_TO_DENSITY_VERSION 1u
typedef struct ages_pcg_normal_to_density_settings {
    ages_pcg_dvec3 normal;             /* default +up */
    double   offset;                   /* default 0 */
    double   strength;                 /* default 1 */
    uint32_t density_mode;             /* AGES_PCG_N2D_*; default SET */
    uint32_t _pad0;
} ages_pcg_normal_to_density_settings;
AGES_ASSERT_SIZE(ages_pcg_normal_to_density_settings, 48);

#define AGES_PCG_SEEDSRC_RANDOM_STREAM   0
#define AGES_PCG_SEEDSRC_HASH_ATTRIBUTE  1
#define AGES_PCG_SEEDSRC_HASH_STRING     2
#define AGES_PCG_GENERATE_SEED_VERSION 1u
typedef struct ages_pcg_generate_seed_settings {
    uint32_t source;                   /* AGES_PCG_SEEDSRC_*; default RANDOM_STREAM */
    uint32_t source_string;            /* string (HASH_STRING) */
    uint32_t seed_source_sel;          /* HASH_ATTRIBUTE */
    uint32_t reset_seed_per_input;     /* flag; default 1 */
    uint32_t output_sel;               /* default "$Seed" */
    uint32_t _pad0;
} ages_pcg_generate_seed_settings;
AGES_ASSERT_SIZE(ages_pcg_generate_seed_settings, 24);

/* ---- attributes ------------------------------------------------------------------ */
#define AGES_PCG_ANOISE_SET      0
#define AGES_PCG_ANOISE_MINIMUM  1
#define AGES_PCG_ANOISE_MAXIMUM  2
#define AGES_PCG_ANOISE_ADD      3
#define AGES_PCG_ANOISE_MULTIPLY 4
#define AGES_PCG_ATTRIBUTE_NOISE_VERSION 1u
typedef struct ages_pcg_attribute_noise_settings {
    uint32_t input_sel;                /* default "$Density" */
    uint32_t output_sel;               /* default: same as input */
    uint32_t mode;                     /* AGES_PCG_ANOISE_*; default SET */
    float    noise_min;                /* default 0 */
    float    noise_max;                /* default 1 */
    uint32_t invert_source;            /* flag; default 0 */
    uint32_t clamp_result;             /* flag; default 0 */
    uint32_t has_custom_seed_source;   /* flag; default 0 */
    uint32_t custom_seed_sel;
    uint32_t _pad0;
} ages_pcg_attribute_noise_settings;
AGES_ASSERT_SIZE(ages_pcg_attribute_noise_settings, 40);

#define AGES_PCG_FILTEROP_GREATER          0
#define AGES_PCG_FILTEROP_GREATER_OR_EQUAL 1
#define AGES_PCG_FILTEROP_LESSER           2
#define AGES_PCG_FILTEROP_LESSER_OR_EQUAL  3
#define AGES_PCG_FILTEROP_EQUAL            4
#define AGES_PCG_FILTEROP_NOT_EQUAL        5
#define AGES_PCG_FILTEROP_SUBSTRING        6
#define AGES_PCG_FILTEROP_MATCHES          7

/* One threshold: a constant, or an attribute of the "Filter" input (by index, or
 * by spatial query at each point's position when use_spatial_query is set). */
typedef struct ages_pcg_filter_threshold {
    ages_pcg_constant constant;
    uint32_t use_constant;             /* flag; default 0 */
    uint32_t attribute_sel;            /* threshold attribute in the Filter data */
    uint32_t use_spatial_query;        /* flag; default 0 */
    uint32_t inclusive;                /* range filter only; flag; default 1 */
} ages_pcg_filter_threshold;
AGES_ASSERT_SIZE(ages_pcg_filter_threshold, 32);

#define AGES_PCG_ATTRIBUTE_FILTER_VERSION 1u
typedef struct ages_pcg_attribute_filter_settings {
    uint32_t op;                       /* AGES_PCG_FILTEROP_*; default GREATER */
    uint32_t target_sel;               /* attribute tested */
    ages_pcg_filter_threshold threshold;
    uint32_t generate_output_even_if_empty; /* flag; default 1 */
    uint32_t _pad0;
} ages_pcg_attribute_filter_settings;
AGES_ASSERT_SIZE(ages_pcg_attribute_filter_settings, 48);

#define AGES_PCG_ATTRIBUTE_FILTER_RANGE_VERSION 1u
typedef struct ages_pcg_attribute_filter_range_settings {
    uint32_t target_sel;
    uint32_t generate_output_even_if_empty; /* flag; default 1 */
    ages_pcg_filter_threshold min_threshold;
    ages_pcg_filter_threshold max_threshold;
} ages_pcg_attribute_filter_range_settings;
AGES_ASSERT_SIZE(ages_pcg_attribute_filter_range_settings, 72);

/* Maths operations: unary 1-12, binary 32-42, ternary 64-67. */
#define AGES_PCG_MATH_SIGN       1
#define AGES_PCG_MATH_FRAC       2
#define AGES_PCG_MATH_TRUNCATE   3
#define AGES_PCG_MATH_ROUND      4
#define AGES_PCG_MATH_SQRT       5
#define AGES_PCG_MATH_ABS        6
#define AGES_PCG_MATH_FLOOR      7
#define AGES_PCG_MATH_CEIL       8
#define AGES_PCG_MATH_ONE_MINUS  9
#define AGES_PCG_MATH_INC        10
#define AGES_PCG_MATH_DEC        11
#define AGES_PCG_MATH_NEGATE     12
#define AGES_PCG_MATH_ADD        32
#define AGES_PCG_MATH_SUBTRACT   33
#define AGES_PCG_MATH_MULTIPLY   34
#define AGES_PCG_MATH_DIVIDE     35
#define AGES_PCG_MATH_MAX        36
#define AGES_PCG_MATH_MIN        37
#define AGES_PCG_MATH_POW        38
#define AGES_PCG_MATH_CLAMP_MIN  39
#define AGES_PCG_MATH_CLAMP_MAX  40
#define AGES_PCG_MATH_MODULO     41
#define AGES_PCG_MATH_SET        42
#define AGES_PCG_MATH_CLAMP      64
#define AGES_PCG_MATH_LERP       65
#define AGES_PCG_MATH_MUL_ADD    66
#define AGES_PCG_MATH_ADD_MODULO 67
#define AGES_PCG_METADATA_MATHS_VERSION 1u
typedef struct ages_pcg_metadata_maths_settings {
    uint32_t operation;                /* AGES_PCG_MATH_*; default ADD */
    uint32_t force_rounding_to_int;    /* flag; default 0 */
    uint32_t force_to_double;          /* flag; default 0 */
    uint32_t input1_sel;               /* default "@Last" of InA */
    uint32_t input2_sel;
    uint32_t input3_sel;
    uint32_t output_sel;               /* default "@Source" */
    uint32_t output_data_from_pin;     /* name of the pin whose data is copied to Out; default "InA" */
} ages_pcg_metadata_maths_settings;
AGES_ASSERT_SIZE(ages_pcg_metadata_maths_settings, 32);

/* ---- control flow ----------------------------------------------------------------- */
#define AGES_PCG_BRANCH_VERSION 1u
typedef struct ages_pcg_branch_settings {
    uint32_t output_to_b;              /* flag; default 0 (overridable: the usual way to branch on a parameter) */
    uint32_t _pad0;
} ages_pcg_branch_settings;
AGES_ASSERT_SIZE(ages_pcg_branch_settings, 8);

#define AGES_PCG_SWITCH_INTEGER 0
#define AGES_PCG_SWITCH_STRING  1
#define AGES_PCG_SWITCH_VERSION 1u
typedef struct ages_pcg_switch_settings {
    uint64_t options_offset;           /* int32_t[option_count] (INTEGER) or uint32 string offsets (STRING) */
    uint32_t option_count;             /* one output pin per option, in order, then "Default" */
    uint32_t selection_mode;           /* AGES_PCG_SWITCH_*; default INTEGER */
    int32_t  integer_selection;        /* default 0 */
    uint32_t string_selection;         /* string */
} ages_pcg_switch_settings;
AGES_ASSERT_SIZE(ages_pcg_switch_settings, 24);

/* ---- spawners ---------------------------------------------------------------------- */
#define AGES_PCG_MESHSEL_WEIGHTED             0
#define AGES_PCG_MESHSEL_BY_ATTRIBUTE         1 /* an ASSET attribute names the asset per point */
#define AGES_PCG_MESHSEL_WEIGHTED_BY_CATEGORY 2 /* an attribute names the category; weighted within it */

/* One selectable asset. asset_id names a host mesh+materials entry (MESH_SPAWNER)
 * or a host prefab (PREFAB_SPAWNER), resolved by the host's graph asset table. */
typedef struct ages_pcg_spawn_entry {
    uint64_t asset_id;
    int32_t  weight;                   /* > 0 to be selectable; default 1 */
    uint32_t category;                 /* string (WEIGHTED_BY_CATEGORY) */
    ages_pcg_dbox local_bounds;        /* asset bounds, for apply_bounds_to_points */
} ages_pcg_spawn_entry;
AGES_ASSERT_SIZE(ages_pcg_spawn_entry, 64);

#define AGES_PCG_SPAWNER_VERSION 1u
typedef struct ages_pcg_spawner_settings { /* MESH_SPAWNER and PREFAB_SPAWNER */
    uint64_t entries_offset;           /* ages_pcg_spawn_entry[entry_count] */
    uint64_t packer_offset;            /* uint32 selector string offsets[packer_count]: attributes packed
                                          into per-instance custom floats, in order (vectors expand) */
    uint32_t entry_count;
    uint32_t selector;                 /* AGES_PCG_MESHSEL_*; default WEIGHTED */
    uint32_t attribute_sel;            /* BY_ATTRIBUTE: ASSET attribute; BY_CATEGORY: category attribute */
    uint32_t out_attribute_name;       /* ASSET attribute written on output points; 0 = none */
    uint32_t apply_bounds_to_points;   /* flag; default 1 */
    uint32_t packer_count;
    uint32_t merge_inputs;             /* flag: one batch per entry across all inputs; default 1 */
    uint32_t _pad0;
} ages_pcg_spawner_settings;
AGES_ASSERT_SIZE(ages_pcg_spawner_settings, 48);

#define AGES_PCG_DEBUGCOLOR_DENSITY   0
#define AGES_PCG_DEBUGCOLOR_COLOR     1
#define AGES_PCG_DEBUGCOLOR_ATTRIBUTE 2
#define AGES_PCG_DEBUG_VERSION 1u
typedef struct ages_pcg_debug_settings {
    uint32_t color_mode;               /* AGES_PCG_DEBUGCOLOR_*; default DENSITY */
    uint32_t color_sel;                /* ATTRIBUTE mode */
    float    point_scale;              /* default 1 */
    uint32_t _pad0;
} ages_pcg_debug_settings;
AGES_ASSERT_SIZE(ages_pcg_debug_settings, 16);

AGES_END_C

#endif /* AGES_PCG_NODES_H */
