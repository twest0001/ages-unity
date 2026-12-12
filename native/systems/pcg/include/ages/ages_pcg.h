/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_pcg.h - procedural generation graph: a node graph that samples surfaces,
 * splines, volumes and meshes into points, filters and transforms them, and
 * emits spawn batches (instanced meshes or host prefabs). Deterministic and
 * incremental (cell-partitioned, cached). Public C API of the "pcg" system library.
 *
 * Design: docs/systems/pcg/DESIGN.md. Our own code: this header contains no
 * code or layout derived from Unreal Engine. Node settings, which do mirror
 * Unreal Engine's, live in the EULA-licensed ages_pcg_nodes.h.
 *
 * Engine-neutral. All lengths and positions are in host units and host axes.
 * The library reads host->space only for "up" (heights, 2D grids, projections),
 * the right/forward plane axes, handedness (sign of yaw) and meters_per_unit
 * (densities per square metre, grid sizes given in metres).
 *
 * Precision: internal positions are double. Host input uses double structs
 * (ages_pcg_dvec3 ...) where positions are world-scale; spawn output is float
 * ages_transform relative to a host-chosen origin (floating origin).
 *
 * Threading (docs/ARCHITECTURE.md section 4):
 *   MAIN  never concurrent with any other call into this system;
 *   READ  concurrent with other READ and RANGE calls;
 *   RANGE job-safe over a disjoint index range [begin, end).
 * Generation runs in waves: exec_begin (MAIN) -> N x exec_run_range (RANGE,
 * scheduled by the engine's job system) -> exec_end (MAIN). RANGE calls never
 * call back into the engine; scene queries (raycasts) leave as batched host
 * queries between waves.
 *
 * Every table function takes the plugin context first and returns ages_result.
 * Handles are ages_ ids (index+1 | generation << 32) and survive a hot swap.
 */
#ifndef AGES_PCG_H
#define AGES_PCG_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_PCG_API_MAJOR 1u
#define AGES_PCG_API_MINOR 0u
#define AGES_PCG_STATE_SCHEMA 1u

/* ---- limits (also answered by desc->query under the lowercase name) -------- */
#define AGES_PCG_MAX_WORLDS          64u
#define AGES_PCG_MAX_GENERATORS      65536u     /* per world */
#define AGES_PCG_MAX_SOURCES         1048576u   /* per world */
#define AGES_PCG_MAX_SOURCE_TAGS     8u
#define AGES_PCG_MAX_GRID_LEVELS     8u         /* distinct grid sizes used by one graph */
#define AGES_PCG_MAX_POINTS_PER_DATA 268435456u /* 2^28 */
#define AGES_PCG_MAX_CUSTOM_FLOATS   32u        /* per spawned instance */
#define AGES_PCG_MAX_GRAPH_NODES     65535u
#define AGES_PCG_DEFAULT_WAVE_ITEMS  4096u

#define AGES_PCG_NONE 0xFFFFFFFFu /* "no index" for node, pin, string or field */

/* ---- handles ---------------------------------------------------------------- */
AGES_DEFINE_HANDLE(ages_pcg_world);
AGES_DEFINE_HANDLE(ages_pcg_generator);

/* ---- wide maths (positions at world scale) --------------------------------- */
typedef struct ages_pcg_dvec3 { double x, y, z; } ages_pcg_dvec3;
typedef struct ages_pcg_dquat { double x, y, z, w; } ages_pcg_dquat;
typedef struct ages_pcg_dbox { ages_pcg_dvec3 min, max; } ages_pcg_dbox; /* empty if any min > max */
typedef struct ages_pcg_dtransform {
    ages_pcg_dquat rot;   /* unit quaternion, xyzw */
    ages_pcg_dvec3 pos;
    ages_pcg_dvec3 scale;
} ages_pcg_dtransform;
AGES_ASSERT_SIZE(ages_pcg_dvec3, 24);
AGES_ASSERT_SIZE(ages_pcg_dquat, 32);
AGES_ASSERT_SIZE(ages_pcg_dbox, 48);
AGES_ASSERT_SIZE(ages_pcg_dtransform, 80);

/* ---- cells -------------------------------------------------------------------- *
 * A generator is either unpartitioned (one cell, grid AGES_PCG_GRID_UNBOUNDED) or
 * partitioned into grid cells. Cell (x, y, z) at grid size G covers
 * [x*G, (x+1)*G) along space.right, [y*G, (y+1)*G) along space.forward and, for
 * 3D grids only, [z*G, (z+1)*G) along space.up; 2D grids use z = 0. Coordinates
 * are world-anchored (not generator-anchored), so seeds and cells are stable
 * when a generator moves or grows. */
#define AGES_PCG_GRID_UNBOUNDED 0u
typedef struct ages_pcg_cell_key {
    int32_t  x, y, z;
    uint32_t grid_m; /* grid size in metres (power of two, 4..4194304), or AGES_PCG_GRID_UNBOUNDED */
} ages_pcg_cell_key;
AGES_ASSERT_SIZE(ages_pcg_cell_key, 16);

/* ---- data kinds (bit mask; pins declare which they accept) ----------------- */
#define AGES_PCG_DATA_POINT        (1u << 0)
#define AGES_PCG_DATA_SPLINE       (1u << 1)
#define AGES_PCG_DATA_HEIGHTFIELD  (1u << 2)  /* terrain-like surface sampled natively */
#define AGES_PCG_DATA_HOST_SURFACE (1u << 3)  /* surface resolved by host ray queries */
#define AGES_PCG_DATA_VOLUME       (1u << 4)
#define AGES_PCG_DATA_MESH         (1u << 5)
#define AGES_PCG_DATA_POLYGON2D    (1u << 6)  /* reserved */
#define AGES_PCG_DATA_TEXTURE      (1u << 7)  /* reserved */
#define AGES_PCG_DATA_COMPOSITE    (1u << 8)  /* lazy union / intersection / difference / projection */
#define AGES_PCG_DATA_PARAM        (1u << 9)  /* attribute set (rows, no positions) */
#define AGES_PCG_DATA_OTHER        (1u << 10)
#define AGES_PCG_DATA_CURVE    (AGES_PCG_DATA_SPLINE | AGES_PCG_DATA_POLYGON2D)
#define AGES_PCG_DATA_SURFACE  (AGES_PCG_DATA_HEIGHTFIELD | AGES_PCG_DATA_HOST_SURFACE | AGES_PCG_DATA_TEXTURE)
#define AGES_PCG_DATA_CONCRETE (AGES_PCG_DATA_POINT | AGES_PCG_DATA_CURVE | AGES_PCG_DATA_SURFACE | AGES_PCG_DATA_VOLUME | AGES_PCG_DATA_MESH)
#define AGES_PCG_DATA_SPATIAL  (AGES_PCG_DATA_CONCRETE | AGES_PCG_DATA_COMPOSITE)
#define AGES_PCG_DATA_ANY      (AGES_PCG_DATA_SPATIAL | AGES_PCG_DATA_PARAM | AGES_PCG_DATA_OTHER)

/* ---- attribute types --------------------------------------------------------- *
 * Element layout in host views (stride may be larger):
 *   F32 float | F64 double | I32 int32_t | I64 int64_t | BOOL uint32_t (0/1)
 *   VEC2 double[2] | VEC3 double[3] | VEC4 double[4] | QUAT double[4] xyzw
 *   EULER double[3] degrees (pitch about right, yaw about up, roll about forward)
 *   TRANSFORM ages_pcg_dtransform | NAME uint32_t name id | ASSET uint64_t host asset id
 *   STRING: input views hold `const char*` (UTF-8, copied); output views hold
 *           uint32_t string ids, resolved with strings_get. */
#define AGES_PCG_ATTR_F32       1
#define AGES_PCG_ATTR_F64       2
#define AGES_PCG_ATTR_I32       3
#define AGES_PCG_ATTR_I64       4
#define AGES_PCG_ATTR_VEC2      5
#define AGES_PCG_ATTR_VEC3      6
#define AGES_PCG_ATTR_VEC4      7
#define AGES_PCG_ATTR_QUAT      8
#define AGES_PCG_ATTR_TRANSFORM 9
#define AGES_PCG_ATTR_BOOL      10
#define AGES_PCG_ATTR_NAME      11
#define AGES_PCG_ATTR_STRING    12
#define AGES_PCG_ATTR_EULER     13
#define AGES_PCG_ATTR_ASSET     14

/* Attribute domains. */
#define AGES_PCG_DOMAIN_ELEMENTS 0 /* one value per point / vertex / row */
#define AGES_PCG_DOMAIN_DATA     1 /* one value per data ("@Data" in selectors) */

/* A typed column of host values: point attributes, parameter rows, or a single
 * graph-parameter value (count == 1). */
typedef struct ages_pcg_attr_column {
    uint32_t   name_id;  /* ages_name_id of the attribute name */
    int32_t    type;     /* AGES_PCG_ATTR_* */
    ages_cview data;     /* count = rows */
} ages_pcg_attr_column;
AGES_ASSERT_SIZE(ages_pcg_attr_column, 32);

/* A point with all built-in properties (import, inspection). */
typedef struct ages_pcg_point {
    ages_pcg_dtransform transform;
    ages_pcg_dvec3 bounds_min;   /* local space; default (-1,-1,-1) */
    ages_pcg_dvec3 bounds_max;   /* local space; default (1,1,1) */
    double   color[4];           /* rgba; default (1,1,1,1) */
    float    density;            /* [0,1] by convention; default 1 */
    float    steepness;          /* [0,1]; default 0.5 */
    int32_t  seed;
    uint32_t _pad0;
} ages_pcg_point;
AGES_ASSERT_SIZE(ages_pcg_point, 176);

/* ---- graph assets (host-owned, re-registered after a swap) ---------------------
 * The blob format is ages_pcg_graph.h. Registration validates (the blob is
 * untrusted) and compiles; problems are listed by asset_diagnostics. */
#define AGES_PCG_DIAG_MESSAGE_BYTES 112u
typedef struct ages_pcg_diag {
    int32_t  severity;    /* AGES_LOG_WARN or AGES_LOG_ERROR */
    int32_t  code;        /* AGES_PCG_DIAG_* */
    uint32_t node_index;  /* AGES_PCG_NONE = whole graph */
    uint32_t pin_index;   /* AGES_PCG_NONE = whole node */
    char     message[AGES_PCG_DIAG_MESSAGE_BYTES]; /* UTF-8, truncated, NUL-terminated */
} ages_pcg_diag;
AGES_ASSERT_SIZE(ages_pcg_diag, 128);

#define AGES_PCG_DIAG_BAD_BLOB          1 /* structure, sizes or offsets invalid */
#define AGES_PCG_DIAG_UNKNOWN_NODE_KIND 2 /* node kind unknown to this build (node is culled) */
#define AGES_PCG_DIAG_BAD_SETTINGS      3 /* settings version/size/value invalid */
#define AGES_PCG_DIAG_CYCLE             4
#define AGES_PCG_DIAG_TYPE_MISMATCH     5 /* edge connects incompatible data kinds */
#define AGES_PCG_DIAG_MISSING_INPUT     6 /* required pin unconnected */
#define AGES_PCG_DIAG_BAD_SELECTOR      7 /* attribute selector does not parse */
#define AGES_PCG_DIAG_MISSING_SUBGRAPH  8 /* subgraph asset not registered (yet) */
#define AGES_PCG_DIAG_GRID_ORDER        9 /* a node reads from a finer grid than its own */
#define AGES_PCG_DIAG_RUNTIME           10 /* reported by a node while generating */

typedef struct ages_pcg_asset_info {
    uint32_t size; uint32_t version;   /* AGES_PCG_ASSET_INFO_VERSION */
    uint32_t node_count;
    uint32_t task_count;               /* after compilation (subgraphs inlined, reroutes removed) */
    uint32_t param_count;
    uint32_t grid_count;               /* distinct grid sizes used */
    uint32_t error_count;
    uint32_t warning_count;
    uint64_t content_crc;              /* CRC of the blob; part of every cache key */
} ages_pcg_asset_info;
#define AGES_PCG_ASSET_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_pcg_asset_info, 40);

/* ---- worlds -------------------------------------------------------------------- */
#define AGES_PCG_WORLD_KEEP_INSPECTION 1u /* keep inspected node outputs (editor) */

typedef struct ages_pcg_world_desc {
    uint32_t size; uint32_t version;   /* AGES_PCG_WORLD_DESC_VERSION */
    uint64_t user;
    double   seed_quantum;             /* host units per step of position-derived seeds;
                                          0 = 0.01 m (1 cm) / space.meters_per_unit */
    uint64_t cache_budget_bytes;       /* intermediate result cache; 0 = 256 MiB */
    uint32_t generator_capacity;       /* hints, 0 = default */
    uint32_t source_capacity;
    uint32_t flags;                    /* AGES_PCG_WORLD_* */
    uint32_t _pad0;
} ages_pcg_world_desc;
#define AGES_PCG_WORLD_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_pcg_world_desc, 48);

/* ---- sources: host data that graphs read --------------------------------------
 * Sources are host-owned. source_set copies the content into the library; the
 * library keeps only ids, revisions and content CRCs in its state, so the host
 * re-registers every source after a hot swap (same ids). Graphs find sources with
 * the "get sources" node (by kind and tags) and only see sources that overlap the
 * cell being generated. Re-setting a source dirties the cells its old and new
 * bounds overlap (heightfields: only the tiles whose samples changed). */
#define AGES_PCG_SOURCE_HEIGHTFIELD 1
#define AGES_PCG_SOURCE_SPLINE      2
#define AGES_PCG_SOURCE_VOLUME      3
#define AGES_PCG_SOURCE_MESH        4
#define AGES_PCG_SOURCE_POINTS      5
#define AGES_PCG_SOURCE_PARAMS      6

/* Heightfield: a regular grid in the source's local frame. Sample (i, j) sits at
 * local position right*(i*spacing_x) + forward*(j*spacing_y) + up*(h*height_scale),
 * with right/forward/up from host->space, then the source transform applies. */
#define AGES_PCG_HF_LAYER_U8  1 /* uint8 weights, 255 = 1.0 */
#define AGES_PCG_HF_LAYER_F32 2
typedef struct ages_pcg_hf_layer {
    uint32_t   name_id;  /* becomes a float attribute of sampled points */
    int32_t    format;   /* AGES_PCG_HF_LAYER_* */
    ages_cview weights;  /* samples_x * samples_y, row-major (j, then i) */
} ages_pcg_hf_layer;
AGES_ASSERT_SIZE(ages_pcg_hf_layer, 32);

typedef struct ages_pcg_heightfield_desc {
    uint32_t size; uint32_t version;   /* AGES_PCG_HEIGHTFIELD_DESC_VERSION */
    uint32_t samples_x;                /* >= 2 */
    uint32_t samples_y;                /* >= 2 */
    double   spacing_x;                /* host units between samples along space.right */
    double   spacing_y;                /* along space.forward */
    double   height_scale;             /* local height = sample * height_scale */
    ages_cview heights;                /* float[samples_x * samples_y], row-major (j, then i) */
    ages_cview normals;                /* optional ages_vec3[same], world-space unit normals;
                                          data == null: computed by central differences */
    uint32_t layer_count;
    uint32_t _pad0;
    const ages_pcg_hf_layer* layers;
} ages_pcg_heightfield_desc;
#define AGES_PCG_HEIGHTFIELD_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_pcg_heightfield_desc, 104);

/* Spline: cubic Hermite control points in the source's local frame. Bezier hosts
 * convert exactly: leave_tangent = 3 * (out handle - position),
 * arrive_tangent = 3 * (position - in handle). */
#define AGES_PCG_INTERP_CURVE    1
#define AGES_PCG_INTERP_LINEAR   2
#define AGES_PCG_INTERP_CONSTANT 3
typedef struct ages_pcg_spline_point {
    ages_pcg_dvec3 position;
    ages_pcg_dvec3 arrive_tangent;
    ages_pcg_dvec3 leave_tangent;
    ages_pcg_dquat rotation;   /* up/forward frame of the point */
    ages_pcg_dvec3 scale;
    int32_t  interp;           /* AGES_PCG_INTERP_*, for the segment leaving this point */
    uint32_t _pad0;
} ages_pcg_spline_point;
AGES_ASSERT_SIZE(ages_pcg_spline_point, 136);

typedef struct ages_pcg_spline_desc {
    uint32_t size; uint32_t version;   /* AGES_PCG_SPLINE_DESC_VERSION */
    uint32_t point_count;              /* >= 2 */
    uint32_t closed;                   /* 1 = closed loop */
    const ages_pcg_spline_point* points;
    const ages_pcg_attr_column* point_attributes; /* per control point, interpolated by key */
    uint32_t point_attribute_count;
    uint32_t _pad0;
} ages_pcg_spline_desc;
#define AGES_PCG_SPLINE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_pcg_spline_desc, 40);

/* Volume: an oriented box (source transform) with a soft edge. */
typedef struct ages_pcg_volume_desc {
    uint32_t size; uint32_t version;   /* AGES_PCG_VOLUME_DESC_VERSION */
    ages_pcg_dvec3 half_extents;       /* local */
    float    steepness;                /* density falloff, as point steepness; 1 = hard box */
    uint32_t _pad0;
} ages_pcg_volume_desc;
#define AGES_PCG_VOLUME_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_pcg_volume_desc, 40);

/* Mesh: indexed triangles in the source's local frame. */
typedef struct ages_pcg_mesh_desc {
    uint32_t size; uint32_t version;   /* AGES_PCG_MESH_DESC_VERSION */
    ages_cview positions;              /* ages_vec3[vertex_count] */
    ages_cview indices;                /* uint32_t[triangle_count * 3] */
    ages_cview normals;                /* optional ages_vec3[vertex_count] */
    ages_cview colors;                 /* optional float[4][vertex_count] (rgba) */
    ages_cview uv0;                    /* optional float[2][vertex_count] */
    const ages_pcg_attr_column* vertex_attributes;
    uint32_t vertex_attribute_count;
    uint32_t _pad0;
} ages_pcg_mesh_desc;
#define AGES_PCG_MESH_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_pcg_mesh_desc, 144);

/* Points: host-made point data (e.g. hand-placed markers), in world space. */
typedef struct ages_pcg_points_desc {
    uint32_t size; uint32_t version;   /* AGES_PCG_POINTS_DESC_VERSION */
    ages_cview points;                 /* ages_pcg_point[count] */
    const ages_pcg_attr_column* attributes;
    uint32_t attribute_count;
    uint32_t _pad0;
} ages_pcg_points_desc;
#define AGES_PCG_POINTS_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_pcg_points_desc, 48);

/* Params: an attribute set (table) such as a biome definition. Not spatial:
 * every cell sees it. */
typedef struct ages_pcg_params_desc {
    uint32_t size; uint32_t version;   /* AGES_PCG_PARAMS_DESC_VERSION */
    const ages_pcg_attr_column* columns; /* all with the same row count */
    uint32_t column_count;
    uint32_t _pad0;
} ages_pcg_params_desc;
#define AGES_PCG_PARAMS_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_pcg_params_desc, 24);

typedef struct ages_pcg_source_desc {
    uint32_t size; uint32_t version;   /* AGES_PCG_SOURCE_DESC_VERSION */
    uint64_t source_id;                /* host-chosen, nonzero, unique in the world */
    uint64_t revision;                 /* host change counter; setting an existing source
                                          with an equal revision is a no-op */
    int32_t  kind;                     /* AGES_PCG_SOURCE_* */
    uint32_t tag_count;                /* <= AGES_PCG_MAX_SOURCE_TAGS */
    uint32_t tags[AGES_PCG_MAX_SOURCE_TAGS]; /* name ids, matched by "get sources" */
    ages_pcg_dtransform transform;     /* local -> world */
    const void* kind_desc;             /* ages_pcg_<kind>_desc matching `kind` */
    const ages_pcg_dbox* dirty_hint;   /* optional world box of the change (null = library decides) */
} ages_pcg_source_desc;
#define AGES_PCG_SOURCE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_pcg_source_desc, 160);

/* ---- generators (a graph instanced over a box) ------------------------------- */
#define AGES_PCG_GEN_PARTITIONED   1u  /* split into grid cells (else one unbounded cell) */
#define AGES_PCG_GEN_RUNTIME       2u  /* cells generated/cleaned around generation sources */
#define AGES_PCG_GEN_ON_CREATE     4u  /* request GENERATE when created / re-registered */
#define AGES_PCG_GEN_GRID_3D       8u  /* 3D cells (default 2D: cells span all heights) */
#define AGES_PCG_GEN_DISABLED      16u /* keep state, run nothing */

typedef struct ages_pcg_generator_desc {
    uint32_t size; uint32_t version;   /* AGES_PCG_GENERATOR_DESC_VERSION */
    uint64_t graph_asset_id;
    uint64_t user;                     /* host value echoed in events */
    ages_pcg_dtransform transform;     /* generator box frame (local -> world) */
    ages_pcg_dvec3 half_extents;       /* local box half size */
    int32_t  seed;                     /* combined with node seeds */
    uint32_t flags;                    /* AGES_PCG_GEN_* */
    uint32_t default_grid_m;           /* partition grid in metres; 0 = the graph's default */
    float    generation_radius_scale;  /* RUNTIME: multiplies per-grid generation radii; 0 = 1 */
    float    cleanup_radius_scale;     /* RUNTIME: multiplies cleanup radii; 0 = 1 */
    uint32_t param_count;              /* graph parameter overrides */
    const ages_pcg_attr_column* params; /* each with data.count == 1 */
} ages_pcg_generator_desc;
#define AGES_PCG_GENERATOR_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_pcg_generator_desc, 160);

#define AGES_PCG_REQUEST_GENERATE    1 /* generate missing cells (within bounds, or all) */
#define AGES_PCG_REQUEST_CLEANUP     2 /* remove outputs (events BATCH_REMOVED) */
#define AGES_PCG_REQUEST_REFRESH     3 /* regenerate dirty cells only */
#define AGES_PCG_REQUEST_REGENERATE  4 /* regenerate, bypassing the result cache */

#define AGES_PCG_GEN_STATE_IDLE       0
#define AGES_PCG_GEN_STATE_QUEUED     1
#define AGES_PCG_GEN_STATE_RUNNING    2
#define AGES_PCG_GEN_STATE_WAITING    3 /* waiting for host queries */

typedef struct ages_pcg_generator_info {
    uint32_t size; uint32_t version;   /* AGES_PCG_GENERATOR_INFO_VERSION */
    int32_t  state;                    /* AGES_PCG_GEN_STATE_* */
    uint32_t cells_generated;
    uint32_t cells_queued;
    uint32_t cells_dirty;
    uint32_t batch_count;
    uint32_t error_count;              /* runtime node errors in the last generation */
    uint64_t instance_count;           /* across all batches */
    uint64_t last_generation_ns;       /* wall time of the last completed cell set */
} ages_pcg_generator_info;
#define AGES_PCG_GENERATOR_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_pcg_generator_info, 48);

/* Generation sources (cameras, players) drive AGES_PCG_GEN_RUNTIME generators.
 * Cells within the graph's generation radius of any source are generated, nearest
 * and in-view-direction first; cells beyond the cleanup radius of every source are
 * cleaned. */
#define AGES_PCG_GENSRC_HAS_DIRECTION 1u
typedef struct ages_pcg_gen_source {
    uint64_t id;                       /* host-chosen */
    ages_pcg_dvec3 position;
    ages_vec3 direction;               /* unit, if HAS_DIRECTION */
    float    radius_scale;             /* 0 = 1 */
    uint32_t flags;                    /* AGES_PCG_GENSRC_* */
    uint32_t _pad0;
} ages_pcg_gen_source;
AGES_ASSERT_SIZE(ages_pcg_gen_source, 56);

/* ---- execution (waves) --------------------------------------------------------- */
#define AGES_PCG_EXEC_NO_SCHEDULER 1u /* run explicit requests only; ignore generation sources */

typedef struct ages_pcg_exec_params {
    uint32_t size; uint32_t version;   /* AGES_PCG_EXEC_PARAMS_VERSION */
    uint32_t max_work_items;           /* per wave; 0 = AGES_PCG_DEFAULT_WAVE_ITEMS */
    uint32_t max_new_cells;            /* cells started per exec_begin; 0 = unlimited */
    uint32_t worker_count;             /* exec_run_range's worker_index < worker_count */
    uint32_t flags;                    /* AGES_PCG_EXEC_* */
} ages_pcg_exec_params;
#define AGES_PCG_EXEC_PARAMS_VERSION 1u
AGES_ASSERT_SIZE(ages_pcg_exec_params, 24);

#define AGES_PCG_STATUS_IDLE         0 /* nothing to do */
#define AGES_PCG_STATUS_WORK         1 /* run [0, work_count), then exec_end */
#define AGES_PCG_STATUS_WAITING_HOST 2 /* only host queries are pending: fetch, answer, then exec_begin again */

typedef struct ages_pcg_exec_plan {
    uint32_t size; uint32_t version;   /* AGES_PCG_EXEC_PLAN_VERSION */
    int32_t  status;                   /* AGES_PCG_STATUS_* */
    uint32_t work_count;               /* RANGE items in this wave */
    uint32_t pending_queries;          /* host queries waiting for answers */
    uint32_t active_cells;             /* cells with tasks in flight */
    uint32_t queued_cells;             /* cells waiting to start */
    uint32_t _pad0;
} ages_pcg_exec_plan;
#define AGES_PCG_EXEC_PLAN_VERSION 1u
AGES_ASSERT_SIZE(ages_pcg_exec_plan, 32);

typedef struct ages_pcg_exec_stats {
    uint32_t size; uint32_t version;   /* AGES_PCG_EXEC_STATS_VERSION */
    uint32_t tasks_run;
    uint32_t tasks_cached;             /* served from the result cache */
    uint32_t tasks_culled;             /* inactive branches */
    uint32_t cells_completed;
    uint32_t cells_cleaned;
    uint32_t events_pending;
    uint64_t points_produced;
    uint64_t cache_bytes;
} ages_pcg_exec_stats;
#define AGES_PCG_EXEC_STATS_VERSION 1u
AGES_ASSERT_SIZE(ages_pcg_exec_stats, 48);

/* ---- host queries ----------------------------------------------------------------
 * Nodes that need the host scene (world ray hits, raycast projection) issue queries
 * between waves. The host answers them in any order, in one or more submits. */
#define AGES_PCG_QUERY_RAY 1           /* closest hit along origin + t*direction, t in [0, max_distance] */
#define AGES_PCG_QUERY_IGNORE_BACKFACES 1u

typedef struct ages_pcg_query {
    uint64_t query_id;
    int32_t  kind;                     /* AGES_PCG_QUERY_* */
    uint32_t layer_mask;               /* host collision layers, from node settings */
    ages_pcg_dvec3 origin;
    ages_vec3 direction;               /* unit */
    uint32_t flags;                    /* AGES_PCG_QUERY_* flags */
    double   max_distance;
} ages_pcg_query;
AGES_ASSERT_SIZE(ages_pcg_query, 64);

typedef struct ages_pcg_query_result {
    uint64_t query_id;
    uint32_t hit;                      /* 1 = hit */
    uint32_t _pad0;
    ages_pcg_dvec3 position;
    ages_vec3 normal;
    float    distance;
    uint64_t hit_object;               /* host id of the object hit (kept as an ASSET attribute) */
} ages_pcg_query_result;
AGES_ASSERT_SIZE(ages_pcg_query_result, 64);

/* ---- events ------------------------------------------------------------------------ */
#define AGES_PCG_EVENT_BATCH_ADDED    1
#define AGES_PCG_EVENT_BATCH_CHANGED  2 /* same batch id, new content: re-read it */
#define AGES_PCG_EVENT_BATCH_REMOVED  3
#define AGES_PCG_EVENT_CELL_GENERATED 4
#define AGES_PCG_EVENT_CELL_CLEANED   5
#define AGES_PCG_EVENT_GENERATOR_IDLE 6 /* all requested work for the generator is done */
#define AGES_PCG_EVENT_NODE_ERROR     7 /* node_index/code; details in the log */

typedef struct ages_pcg_event {
    int32_t  kind;                     /* AGES_PCG_EVENT_* */
    int32_t  code;                     /* NODE_ERROR: AGES_PCG_DIAG_*; else 0 */
    ages_pcg_generator generator;
    ages_pcg_cell_key cell;
    uint64_t batch_id;                 /* BATCH_* */
    uint64_t user;                     /* the generator's desc.user */
    uint32_t node_index;               /* BATCH_*, NODE_ERROR */
    uint32_t _pad0;
} ages_pcg_event;
AGES_ASSERT_SIZE(ages_pcg_event, 56);

/* ---- spawn batches --------------------------------------------------------------- *
 * One batch per (generator, cell, spawner node, selected entry). The id is a
 * deterministic 64-bit hash of those, so the same generation always produces the
 * same ids. content_hash changes whenever the instances change. */
#define AGES_PCG_BATCH_INSTANCES 1 /* instanced mesh: asset_id names a host mesh+materials entry */
#define AGES_PCG_BATCH_PREFABS   2 /* host objects: asset_id names a host prefab */
#define AGES_PCG_BATCH_DEBUG     3 /* debug boxes: transform * bounds, coloured by density */

#define AGES_PCG_BATCH_REVERSE_CULLING 1u /* negative-determinant transforms: flip winding */

typedef struct ages_pcg_batch_info {
    uint32_t size; uint32_t version;   /* AGES_PCG_BATCH_INFO_VERSION */
    uint64_t batch_id;
    ages_pcg_generator generator;
    ages_pcg_cell_key cell;
    uint64_t asset_id;
    uint64_t content_hash;
    int32_t  kind;                     /* AGES_PCG_BATCH_* */
    uint32_t instance_count;
    uint32_t custom_float_count;       /* per instance, <= AGES_PCG_MAX_CUSTOM_FLOATS */
    uint32_t flags;                    /* AGES_PCG_BATCH_* */
    uint32_t node_index;
    uint32_t entry_index;              /* selector entry within the node */
    ages_pcg_dbox bounds;              /* world bounds of all instances */
} ages_pcg_batch_info;
#define AGES_PCG_BATCH_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_pcg_batch_info, 128);

/* ---- inspection (editor, debugging) ------------------------------------------- */
typedef struct ages_pcg_data_info {
    uint32_t size; uint32_t version;   /* AGES_PCG_DATA_INFO_VERSION */
    uint32_t pin_label;                /* name id of the output pin */
    uint32_t kind;                     /* AGES_PCG_DATA_* (one bit) */
    uint64_t element_count;            /* points, vertices, control points or rows */
    uint32_t attribute_count;
    uint32_t tag_count;
    uint32_t crc;                      /* data CRC used by the cache */
    uint32_t _pad0;
    ages_pcg_dbox bounds;
} ages_pcg_data_info;
#define AGES_PCG_DATA_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_pcg_data_info, 88);

typedef struct ages_pcg_attr_info {
    uint32_t name_id;
    int32_t  type;                     /* AGES_PCG_ATTR_* */
    int32_t  domain;                   /* AGES_PCG_DOMAIN_* */
    uint32_t _pad0;
} ages_pcg_attr_info;
AGES_ASSERT_SIZE(ages_pcg_attr_info, 16);

typedef struct ages_pcg_node_stat {
    uint32_t node_index;
    uint32_t executions;
    uint32_t cache_hits;
    uint32_t culled;
    uint64_t total_ns;
    uint64_t elements_out;
} ages_pcg_node_stat;
AGES_ASSERT_SIZE(ages_pcg_node_stat, 32);

/* ---- function table -------------------------------------------------------------- */
typedef struct ages_pcg_api {
    uint32_t size; uint32_t version;   /* version = AGES_PCG_API_MINOR */

    /* -- graph assets (context-wide; host-owned, re-registered after a swap) -- */
    /* MAIN. Copy, validate and compile `blob` (bytes: stride 1). Replaces an asset
     * with the same id; generators using it become dirty. Succeeds with errors in
     * the diagnostics if the blob is structurally valid; nodes with errors are
     * culled at run time. AGES_ERR_CORRUPT_DATA if the structure is invalid. */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, uint64_t asset_id, ages_cview blob, ages_pcg_asset_info* out_info);
    /* MAIN. Generators using it stop generating (state kept until it returns). */
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, uint64_t asset_id);
    /* READ. AGES_ERR_BUFFER_TOO_SMALL sets *out_count to the total. */
    ages_result (AGES_CALL *asset_diagnostics)(ages_plugin_ctx* ctx, uint64_t asset_id, ages_pcg_diag* out, uint32_t capacity, uint32_t* out_count);

    /* -- worlds -- */
    ages_result (AGES_CALL *world_create)(ages_plugin_ctx* ctx, const ages_pcg_world_desc* desc, ages_pcg_world* out);  /* MAIN */
    ages_result (AGES_CALL *world_destroy)(ages_plugin_ctx* ctx, ages_pcg_world world);                                 /* MAIN */

    /* -- sources -- */
    ages_result (AGES_CALL *source_set)(ages_plugin_ctx* ctx, ages_pcg_world world, const ages_pcg_source_desc* desc);  /* MAIN */
    ages_result (AGES_CALL *source_remove)(ages_plugin_ctx* ctx, ages_pcg_world world, uint64_t source_id);           /* MAIN */

    /* -- generators -- */
    ages_result (AGES_CALL *generator_create)(ages_plugin_ctx* ctx, ages_pcg_world world, const ages_pcg_generator_desc* desc, ages_pcg_generator* out); /* MAIN */
    /* MAIN. Replace the desc; changed bounds, seed, graph or params dirty the affected cells. */
    ages_result (AGES_CALL *generator_update)(ages_plugin_ctx* ctx, ages_pcg_generator gen, const ages_pcg_generator_desc* desc);
    /* MAIN. Emits BATCH_REMOVED for every batch it owns. */
    ages_result (AGES_CALL *generator_destroy)(ages_plugin_ctx* ctx, ages_pcg_generator gen);
    /* MAIN. Queue AGES_PCG_REQUEST_*; `bounds` (world) limits it to overlapping cells, null = all. */
    ages_result (AGES_CALL *generator_request)(ages_plugin_ctx* ctx, ages_pcg_generator gen, int32_t request, const ages_pcg_dbox* bounds);
    ages_result (AGES_CALL *generator_info)(ages_plugin_ctx* ctx, ages_pcg_generator gen, ages_pcg_generator_info* out); /* READ */

    /* -- runtime generation sources -- */
    /* MAIN. Replace the full set (typically once per frame). */
    ages_result (AGES_CALL *gen_sources_set)(ages_plugin_ctx* ctx, ages_pcg_world world, const ages_pcg_gen_source* sources, uint32_t count);

    /* -- execution -- */
    /* MAIN. Schedule (runtime cells, requests, dirty cells), resume tasks whose
     * queries were answered, and build the next wave. Allocates per-item output
     * and per-worker scratch for exec_run_range. */
    ages_result (AGES_CALL *exec_begin)(ages_plugin_ctx* ctx, ages_pcg_world world, const ages_pcg_exec_params* params, ages_pcg_exec_plan* out_plan);
    /* RANGE over [begin, end) of the current wave; worker_index < params.worker_count.
     * Results do not depend on how the host splits ranges or on worker indices. */
    ages_result (AGES_CALL *exec_run_range)(ages_plugin_ctx* ctx, ages_pcg_world world, uint32_t begin, uint32_t end, uint32_t worker_index);
    /* MAIN. Merge wave results in item order, store cache entries, cull inactive
     * branches, finish cells (diff spawn batches, queue events). Every item of the
     * wave must have run. */
    ages_result (AGES_CALL *exec_end)(ages_plugin_ctx* ctx, ages_pcg_world world, ages_pcg_exec_stats* out_stats);
    /* MAIN. Loop begin/run/end with host->parallel_for until idle, waiting for host
     * queries (returns AGES_PCG_STATUS_WAITING_HOST in *out_status), or until
     * `budget_ns` (0 = no limit) has passed after a wave. Editor, CLI and offline use. */
    ages_result (AGES_CALL *exec_run_blocking)(ages_plugin_ctx* ctx, ages_pcg_world world, uint64_t budget_ns, int32_t* out_status);

    /* -- host queries -- */
    ages_result (AGES_CALL *queries_fetch)(ages_plugin_ctx* ctx, ages_pcg_world world, ages_pcg_query* out, uint32_t capacity, uint32_t* out_count);   /* MAIN; each query is handed out once */
    ages_result (AGES_CALL *queries_submit)(ages_plugin_ctx* ctx, ages_pcg_world world, const ages_pcg_query_result* results, uint32_t count); /* MAIN */

    /* -- outputs -- */
    ages_result (AGES_CALL *events_drain)(ages_plugin_ctx* ctx, ages_pcg_world world, ages_pcg_event* out, uint32_t capacity, uint32_t* out_count); /* MAIN */
    ages_result (AGES_CALL *batch_info)(ages_plugin_ctx* ctx, ages_pcg_world world, uint64_t batch_id, ages_pcg_batch_info* out); /* READ */
    /* READ. Copy instances [first, first + n) where n = min(views' counts, remaining).
     * transforms: ages_transform, relative to `origin` (null = world origin).
     * custom: float[custom_float_count] per instance (view may be null).
     * seeds: int32_t per instance (view may be null). */
    ages_result (AGES_CALL *batch_read)(ages_plugin_ctx* ctx, ages_pcg_world world, uint64_t batch_id, uint32_t first,
                                        const ages_pcg_dvec3* origin, ages_view transforms, ages_view custom, ages_view seeds, uint32_t* out_count);

    /* -- inspection (editor) -- */
    /* MAIN. Keep the outputs of `node_index` for every cell generated from now on
     * (enable = 0 drops them). Needs AGES_PCG_WORLD_KEEP_INSPECTION. */
    ages_result (AGES_CALL *inspect_set)(ages_plugin_ctx* ctx, ages_pcg_generator gen, uint32_t node_index, uint32_t enable);
    /* READ. The data items a kept node produced for `cell` (null = the generator's
     * first generated cell). */
    ages_result (AGES_CALL *inspect_data)(ages_plugin_ctx* ctx, ages_pcg_generator gen, const ages_pcg_cell_key* cell, uint32_t node_index,
                                          ages_pcg_data_info* out, uint32_t capacity, uint32_t* out_count);
    ages_result (AGES_CALL *inspect_attributes)(ages_plugin_ctx* ctx, ages_pcg_generator gen, const ages_pcg_cell_key* cell, uint32_t node_index,
                                                uint32_t data_index, ages_pcg_attr_info* out, uint32_t capacity, uint32_t* out_count); /* READ */
    /* READ. Points (ages_pcg_point) of a POINT data item, from `first`. */
    ages_result (AGES_CALL *inspect_points)(ages_plugin_ctx* ctx, ages_pcg_generator gen, const ages_pcg_cell_key* cell, uint32_t node_index,
                                            uint32_t data_index, uint64_t first, ages_view out, uint64_t* out_count);
    /* READ. Values of one attribute in its output layout (see attribute types). */
    ages_result (AGES_CALL *inspect_values)(ages_plugin_ctx* ctx, ages_pcg_generator gen, const ages_pcg_cell_key* cell, uint32_t node_index,
                                            uint32_t data_index, uint32_t name_id, uint64_t first, ages_view out, uint64_t* out_count);
    /* READ. Per-node execution statistics of the generator since creation. */
    ages_result (AGES_CALL *node_stats)(ages_plugin_ctx* ctx, ages_pcg_generator gen, ages_pcg_node_stat* out, uint32_t capacity, uint32_t* out_count);

    /* -- strings and names -- */
    /* MAIN. Remember the text of a name id (for display); returns the id. */
    ages_result (AGES_CALL *name_register)(ages_plugin_ctx* ctx, const char* utf8, uint32_t* out_name_id);
    /* READ. Text of a name id or of a STRING attribute's string id (`is_string` = 1).
     * Writes up to capacity-1 bytes plus NUL; *out_length is the full length. */
    ages_result (AGES_CALL *strings_get)(ages_plugin_ctx* ctx, ages_pcg_world world, uint32_t id, uint32_t is_string,
                                         char* out, uint32_t capacity, uint32_t* out_length);
} ages_pcg_api;

AGES_END_C

#endif /* AGES_PCG_H */
