/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_stream.h - world streaming: grid cells, streaming sources, layer sets,
 * proxy (hierarchical LOD) switching. Public C API of the `stream` system library.
 *
 * Awesome Game Engine Systems (AGES). Our own code (not Epic-derived): this header
 * is the contract; the policy maths behind it is ported under systems/stream/epic/.
 * Design: docs/systems/worldstream/DESIGN.md. Follows the layout rule in ages_abi.h.
 * Port-lead owned: after the first commit, changes are append-only (API minor).
 *
 * The library decides; the engine loads. Per world, per frame:
 *   cells_report (MAIN)  engine says which cells finished loading/activating/unloading
 *   layers_set_state     (MAIN, when gameplay changes a layer)
 *   update_begin (MAIN)  streaming sources in; returns the number of RANGE jobs
 *   update_range (RANGE) N times over [0, job_count), on engine worker threads
 *   update_end   (MAIN)  sorted, budgeted commands out (load / activate / deactivate /
 *                        unload a cell, warm up / show / hide a proxy)
 * The engine executes the commands (async scene loads, SetActive, ...) and reports
 * the resulting cell states back in a later frame.
 *
 * Spatial conventions: the ground plane is spanned by ages_space.right and
 * ages_space.forward; "height" is ages_space.up. All three must be signed basis
 * axes (e.g. (0,1,0)), else world_create returns AGES_ERR_UNSUPPORTED. Distances
 * are host units unless a field name ends in _m (metres, converted with
 * ages_space.meters_per_unit). Angles are radians.
 */
#ifndef AGES_STREAM_H
#define AGES_STREAM_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_STREAM_API_MAJOR       1u
#define AGES_STREAM_API_MINOR       0u
#define AGES_STREAM_STATE_SCHEMA    1u  /* ages_plugin_desc.state_schema */
#define AGES_STREAM_LAYOUT_VERSION  1u  /* cooked layout blob format ("AGSL") */
#define AGES_STREAM_LAYOUT_MAGIC    0x4C534741u /* "AGSL" */

#define AGES_STREAM_NONE 0xFFFFFFFFu    /* "no index" for uint32_t index fields */

AGES_DEFINE_HANDLE(ages_stream_world);

/* ---- states and ops -------------------------------------------------------- */
/* Cell / layer states, ordered: Unloaded < Loaded < Activated.
 * Loaded    = content in memory, not visible / not simulating.
 * Activated = content visible and simulating. */
#define AGES_STREAM_UNLOADED   0
#define AGES_STREAM_LOADED     1
#define AGES_STREAM_ACTIVATED  2
#define AGES_STREAM_FAILED    -1   /* cells_report only: the last op failed; retried later */

/* ages_stream_command.op */
#define AGES_STREAM_OP_NONE          0u
#define AGES_STREAM_OP_LOAD          1u  /* Unloaded -> Loaded: load content, keep it inactive */
#define AGES_STREAM_OP_ACTIVATE      2u  /* Loaded -> Activated */
#define AGES_STREAM_OP_DEACTIVATE    3u  /* Activated -> Loaded */
#define AGES_STREAM_OP_UNLOAD        4u  /* Loaded or Activated -> Unloaded (deactivate first if active) */
#define AGES_STREAM_OP_PROXY_WARMUP  5u  /* index = proxy: make it render-ready but keep it hidden */
#define AGES_STREAM_OP_PROXY_SHOW    6u  /* index = proxy */
#define AGES_STREAM_OP_PROXY_HIDE    7u  /* index = proxy */

/* ages_stream_command.flags */
#define AGES_STREAM_CMD_BLOCKING      (1u << 0) /* a blocking source needs this cell now (critical) */
#define AGES_STREAM_CMD_ALWAYS_LOADED (1u << 1) /* cell is non-spatial / always loaded */
#define AGES_STREAM_CMD_RETRY         (1u << 2) /* re-issued after a FAILED report */

/* Streaming performance (worst over cells that are wanted but not yet visible). */
#define AGES_STREAM_PERF_GOOD       0
#define AGES_STREAM_PERF_SLOW       1
#define AGES_STREAM_PERF_CRITICAL   2
#define AGES_STREAM_PERF_IMMEDIATE  3  /* a source is already inside a missing cell */

/* ---- shared value types ------------------------------------------------------ */
typedef struct ages_stream_aabb {
    ages_vec3 min;
    ages_vec3 max;
} ages_stream_aabb;
AGES_ASSERT_SIZE(ages_stream_aabb, 24);

/* ---- layout (cooked by the editor, registered at runtime) -------------------- */
#define AGES_STREAM_GRID_SQUARE 1  /* fixed power-of-two square levels over the generation bounds */
#define AGES_STREAM_GRID_LOOSE  2  /* unbounded loose hierarchical grid */

/* ages_stream_grid_desc.flags */
#define AGES_STREAM_GRID_3D              (1u << 0) /* loose grids only: cells are cubes, not columns */
#define AGES_STREAM_GRID_BLOCK_ON_SLOW   (1u << 1) /* cells of this grid may block a blocking source */
#define AGES_STREAM_GRID_Z_CULLING       (1u << 2) /* also test height against cell content bounds */
#define AGES_STREAM_GRID_PROXY           (1u << 3) /* holds proxies for proxy_source_grid */
#define AGES_STREAM_GRID_UNALIGNED       (1u << 4) /* square grids: levels offset by half a cell */

typedef struct ages_stream_grid_desc {
    uint32_t  name_id;            /* ages_name_id of the grid name */
    int32_t   kind;               /* AGES_STREAM_GRID_SQUARE / _LOOSE */
    float     cell_size;          /* level-0 cell edge, host units (> 0) */
    float     loading_range;      /* host units (> 0) */
    ages_vec3 origin;             /* host space */
    int32_t   priority;           /* lower streams first (ties: see DESIGN §5.4) */
    uint32_t  flags;              /* AGES_STREAM_GRID_* */
    uint32_t  proxy_source_grid;  /* GRID_PROXY only: grid whose cells this one stands in for; else NONE */
} ages_stream_grid_desc;
AGES_ASSERT_SIZE(ages_stream_grid_desc, 40);

/* A layer: a named group of cells that gameplay switches between states at runtime
 * ("layer sets" = the set of layers a cell belongs to). */
typedef struct ages_stream_layer_desc {
    uint32_t name_id;
    uint32_t parent;              /* layer index, or NONE; effective state = min(own, parent's) */
    int32_t  initial_state;       /* AGES_STREAM_UNLOADED / LOADED / ACTIVATED */
    int32_t  priority;            /* added to the priority of every cell in the layer */
} ages_stream_layer_desc;
AGES_ASSERT_SIZE(ages_stream_layer_desc, 16);

/* ages_stream_cell_desc.flags */
#define AGES_STREAM_CELL_ALWAYS_LOADED (1u << 0) /* non-spatial: wanted whenever its layers allow */
#define AGES_STREAM_CELL_SPATIAL       (1u << 1) /* range-tested against sources */
#define AGES_STREAM_CELL_BLOCK_ON_SLOW (1u << 2)
#define AGES_STREAM_CELL_PROXY         (1u << 3) /* lives in a proxy grid; holds proxies */
#define AGES_STREAM_CELL_2D            (1u << 4) /* infinite height for range tests */

typedef struct ages_stream_cell_desc {
    uint64_t         key;         /* stable id: same grid/level/coords/layer set => same key across re-cooks */
    uint64_t         payload;     /* host's id for the content (scene index, address hash); opaque */
    ages_stream_aabb bounds;      /* streaming bounds, used for range tests */
    ages_stream_aabb content;     /* content bounds, used for priority and height culling */
    uint32_t         grid;        /* grid index */
    int32_t          level;       /* hierarchy level; INT32_MAX for always-loaded cells */
    int32_t          coord[3];    /* grid coordinates (coord[2] = 0 for 2D) */
    uint32_t         layer_first; /* into layer_indices */
    uint32_t         layer_count; /* 0 = no layers = always allowed (Activated) */
    int32_t          priority;    /* lower streams first */
    uint32_t         flags;       /* AGES_STREAM_CELL_* */
    uint32_t         _pad0;
} ages_stream_cell_desc;
AGES_ASSERT_SIZE(ages_stream_cell_desc, 104);

/* A proxy stands in for source_cell while that cell is not visible. It lives in
 * proxy_cell (a cell of a GRID_PROXY grid) and is shown/hidden by commands.
 * source_cell may itself be a proxy cell (hierarchical proxies). */
typedef struct ages_stream_proxy_desc {
    uint64_t payload;             /* host's id for the proxy object */
    uint32_t proxy_cell;
    uint32_t source_cell;
    uint32_t proxy_layer;         /* index into the generation's proxy_layers */
    uint32_t _pad0;
} ages_stream_proxy_desc;
AGES_ASSERT_SIZE(ages_stream_proxy_desc, 24);

/* ages_stream_layout_desc.flags */
#define AGES_STREAM_LAYOUT_LAYER_AND (1u << 0) /* multi-layer cells need ALL layers (default: ANY) */

typedef struct ages_stream_layout_desc {
    uint32_t   size; uint32_t version;   /* sizeof, 1 */
    ages_cview grids;                    /* ages_stream_grid_desc, <= 64 */
    ages_cview layers;                   /* ages_stream_layer_desc */
    ages_cview layer_indices;            /* uint32_t, referenced by cells */
    ages_cview cells;                    /* ages_stream_cell_desc */
    ages_cview proxies;                  /* ages_stream_proxy_desc */
    uint32_t   flags;                    /* AGES_STREAM_LAYOUT_* */
    uint32_t   _pad0;
} ages_stream_layout_desc;
AGES_ASSERT_SIZE(ages_stream_layout_desc, 136);

/* ---- generation (editor/offline: split a scene's objects into cells) ---------- */
/* ages_stream_gen_object.flags */
#define AGES_STREAM_OBJ_SPATIAL       (1u << 0) /* else goes to the always-loaded cell of its layer set */
#define AGES_STREAM_OBJ_BLOCK_ON_SLOW (1u << 1)
#define AGES_STREAM_OBJ_BY_LOCATION   (1u << 2) /* place by bounds centre at level 0 (small props) */

typedef struct ages_stream_gen_object {
    uint64_t         id;          /* host object id (echoed nowhere; for the host's bookkeeping) */
    ages_stream_aabb bounds;      /* host space */
    uint32_t         grid;        /* target grid (not a proxy grid) */
    uint32_t         layer_first; /* into gen_input.layer_indices */
    uint32_t         layer_count;
    uint32_t         proxy_layer; /* index into proxy_layers, or NONE = not represented by proxies */
    int32_t          priority;
    uint32_t         flags;       /* AGES_STREAM_OBJ_* */
} ages_stream_gen_object;
AGES_ASSERT_SIZE(ages_stream_gen_object, 56);

/* Object `from` references object `to`: both must end up in the same cell.
 * Indices are into gen_input.objects. Direction does not matter. */
typedef struct ages_stream_gen_ref {
    uint32_t from;
    uint32_t to;
} ages_stream_gen_ref;
AGES_ASSERT_SIZE(ages_stream_gen_ref, 8);

/* ages_stream_gen_proxy_layer.flags */
#define AGES_STREAM_PROXY_LAYER_SPATIAL (1u << 0) /* else its proxies are always loaded */

typedef struct ages_stream_gen_proxy_layer {
    uint32_t name_id;
    uint32_t grid;                /* GRID_PROXY grid that receives this layer's proxies */
    uint32_t parent;              /* proxy layer for the next level up, or NONE */
    uint32_t flags;               /* AGES_STREAM_PROXY_LAYER_* */
} ages_stream_gen_proxy_layer;
AGES_ASSERT_SIZE(ages_stream_gen_proxy_layer, 16);

/* How cell streaming bounds are computed (ages_stream_gen_input.bounds_mode). */
#define AGES_STREAM_BOUNDS_CELL         0 /* the grid cell's box (default) */
#define AGES_STREAM_BOUNDS_CONTENT      1 /* the union of the content */
#define AGES_STREAM_BOUNDS_MIN_CONTENT  2 /* cell box clipped to content */

typedef struct ages_stream_gen_input {
    uint32_t   size; uint32_t version;   /* sizeof, 1 */
    ages_cview grids;                    /* ages_stream_grid_desc (proxy grids included) */
    ages_cview layers;                   /* ages_stream_layer_desc */
    ages_cview layer_indices;            /* uint32_t */
    ages_cview objects;                  /* ages_stream_gen_object */
    ages_cview references;               /* ages_stream_gen_ref */
    ages_cview proxy_layers;             /* ages_stream_gen_proxy_layer */
    uint32_t   flags;                    /* AGES_STREAM_LAYOUT_* (copied to the output layout) */
    uint32_t   bounds_mode;              /* AGES_STREAM_BOUNDS_* */
} ages_stream_gen_input;
AGES_ASSERT_SIZE(ages_stream_gen_input, 160);

/* Caller-provided output. Call once with null data to get the counts
 * (AGES_ERR_BUFFER_TOO_SMALL fills every *_count with the required count),
 * then again with buffers. Output order is deterministic: cells by
 * (grid, level descending, key), proxies by (proxy_cell, source_cell, proxy_layer).
 * Proxy inputs: a level-0 proxy (source cell not a proxy cell) is built from the
 * objects in source_cell whose proxy_layer matches; a higher-level proxy is built
 * from the proxies held by source_cell whose layer's parent matches. */
typedef struct ages_stream_gen_output {
    uint32_t  size; uint32_t version;    /* sizeof, 1 */
    ages_view cells;                     /* ages_stream_cell_desc; payload = 0 for the host to fill */
    ages_view layer_indices;             /* uint32_t, referenced by the output cells */
    ages_view object_cells;              /* uint32_t per input object: its cell (capacity = objects.count) */
    ages_view object_clusters;           /* uint32_t per input object: cluster index (data may be null) */
    ages_view proxies;                   /* ages_stream_proxy_desc; payload = 0 for the host to fill */
    uint64_t  cell_count;                /* out: written, or required */
    uint64_t  layer_index_count;         /* out */
    uint64_t  proxy_count;               /* out */
    uint64_t  cluster_count;             /* out */
} ages_stream_gen_output;
AGES_ASSERT_SIZE(ages_stream_gen_output, 160);

/* ---- runtime: config, world -------------------------------------------------- */
/* ages_stream_config.flags */
#define AGES_STREAM_CFG_PROXIES         (1u << 0) /* proxies enabled (default on) */
#define AGES_STREAM_CFG_SKIP_UNCHANGED  (1u << 1) /* skip the query when sources/layers/reports are unchanged (default on) */
#define AGES_STREAM_CFG_BLOCK_ON_SLOW   (1u << 2) /* allow RESULT_BLOCK (default on) */

typedef struct ages_stream_config {
    uint32_t size; uint32_t version;     /* sizeof, 1 */
    uint32_t flags;                      /* AGES_STREAM_CFG_* */
    uint32_t max_loads_in_flight;        /* 4; always-loaded cells and blocking frames are exempt */
    uint32_t max_activates_per_frame;    /* 2; 0 = unlimited */
    uint32_t max_deactivates_per_frame;  /* 0 = unlimited */
    uint32_t max_unloads_per_frame;      /* 0 = unlimited */
    uint32_t proxy_warmup_frames;        /* 5; 0 = no warmup */
    uint32_t min_resident_frames;        /* 0 (AGES addition: hysteresis in time) */
    uint32_t retry_delay_frames;         /* 30: wait after a FAILED report before retrying */
    float    unload_range_scale;         /* 1.0 = unload at the loading range; >1 keeps loaded cells longer (AGES addition) */
    float    slow_ratio;                 /* 0.25 */
    float    slow_warning_factor;        /* 2.0 */
    float    block_ratio;                /* 0.25 */
    float    block_warning_factor;       /* 2.0 */
    float    teleport_distance_m;        /* 100: a jump this far resets a source's velocity */
    float    quantize_location_m;        /* 4: source movement below this does not re-query */
    float    quantize_rotation;          /* 0.1745 rad (10 deg) */
    float    velocity_reset_time;        /* 5 s: a gap this long resets velocity */
    uint32_t _pad0;
} ages_stream_config;
AGES_ASSERT_SIZE(ages_stream_config, 80);

typedef struct ages_stream_world_desc {
    uint32_t size; uint32_t version;     /* sizeof, 1 */
    uint64_t layout_asset_id;            /* registered with layout_register */
    const ages_stream_config* config;    /* null = config_default */
} ages_stream_world_desc;
AGES_ASSERT_SIZE(ages_stream_world_desc, 24);

typedef struct ages_stream_world_info {
    uint32_t size; uint32_t version;     /* in: sizeof, 1 */
    uint64_t layout_asset_id;
    uint64_t layout_hash;                /* 64-bit hash of the cooked layout */
    uint64_t frame;                      /* number of update_end calls */
    uint32_t grid_count;
    uint32_t layer_count;
    uint32_t cell_count;
    uint32_t proxy_count;
    uint32_t max_commands;               /* capacity that never defers: cell_count + proxy_count */
    uint32_t _pad0;
} ages_stream_world_info;
AGES_ASSERT_SIZE(ages_stream_world_info, 56);

/* ---- runtime: per-frame arrays (hot path; no headers, versioned by API minor) -- */
/* ages_stream_source.flags */
#define AGES_STREAM_SRC_BLOCK_ON_SLOW  (1u << 0) /* this source may block loading */
#define AGES_STREAM_SRC_VELOCITY_SORT  (1u << 1) /* bias priority toward the movement direction */
#define AGES_STREAM_SRC_FORCE_2D       (1u << 2) /* ignore height even for 3D grids */
#define AGES_STREAM_SRC_EXCLUDE_GRIDS  (1u << 3) /* grid_mask lists grids to skip (default: to include) */
#define AGES_STREAM_SRC_HOST_VELOCITY  (1u << 4) /* use .velocity as given; else the library derives it */
#define AGES_STREAM_SRC_TELEPORTED     (1u << 5) /* reset velocity history this frame */

typedef struct ages_stream_source {
    uint64_t  id;                 /* host-stable id (keys velocity history; survives hot-swap) */
    ages_vec3 position;
    ages_quat rotation;           /* facing = rotation * ages_space.forward */
    ages_vec3 velocity;           /* units/s; read only with SRC_HOST_VELOCITY */
    int32_t   target_state;       /* AGES_STREAM_LOADED or AGES_STREAM_ACTIVATED */
    int32_t   priority;           /* 0 (highest) .. 255 (lowest); 128 = normal */
    uint32_t  flags;              /* AGES_STREAM_SRC_* */
    uint32_t  shape_count;        /* 0 = one sphere of each grid's loading range */
    uint64_t  grid_mask;          /* bit i = grid i; 0 = all grids */
    uint32_t  shape_first;        /* into the shapes view */
    float     extra_radius;       /* added to every shape radius (prediction margin) */
} ages_stream_source;
AGES_ASSERT_SIZE(ages_stream_source, 80);

/* ages_stream_shape.flags */
#define AGES_STREAM_SHAPE_GRID_RANGE (1u << 0) /* radius = grid loading_range * range_scale */
#define AGES_STREAM_SHAPE_SECTOR     (1u << 1) /* a spherical sector of sector_angle around the facing */

typedef struct ages_stream_shape {
    ages_vec3 local_offset;       /* in source space */
    float     radius;             /* host units; ignored with SHAPE_GRID_RANGE */
    ages_quat local_rotation;
    float     range_scale;        /* SHAPE_GRID_RANGE only; 1.0 */
    float     sector_angle;       /* radians, full cone angle; >= 2*pi = sphere */
    uint32_t  flags;              /* AGES_STREAM_SHAPE_* */
    uint32_t  _pad0;
} ages_stream_shape;
AGES_ASSERT_SIZE(ages_stream_shape, 48);

/* ages_stream_frame.flags */
#define AGES_STREAM_FRAME_FORCE_UPDATE (1u << 0) /* run the query even if nothing changed */
#define AGES_STREAM_FRAME_BLOCKING     (1u << 1) /* host is blocking on loads now: lift budgets */
#define AGES_STREAM_FRAME_LOW_PERF     (1u << 2) /* host is over budget: skip non-blocking activations */

typedef struct ages_stream_frame {
    uint32_t size; uint32_t version;     /* sizeof, 1 */
    double   time;                       /* host clock, seconds */
    float    delta;                      /* seconds since the previous update */
    uint32_t flags;                      /* AGES_STREAM_FRAME_* */
} ages_stream_frame;
AGES_ASSERT_SIZE(ages_stream_frame, 24);

/* The engine's view of a cell after executing commands. Report every change,
 * including unrequested ones (e.g. a scene unloaded by gameplay). */
typedef struct ages_stream_cell_report {
    uint32_t cell;
    int32_t  state;               /* AGES_STREAM_UNLOADED / LOADED / ACTIVATED / FAILED */
} ages_stream_cell_report;
AGES_ASSERT_SIZE(ages_stream_cell_report, 8);

typedef struct ages_stream_layer_state {
    uint32_t layer;
    int32_t  state;               /* AGES_STREAM_UNLOADED / LOADED / ACTIVATED */
} ages_stream_layer_state;
AGES_ASSERT_SIZE(ages_stream_layer_state, 8);

/* Commands come out sorted: deactivate/unload first, then activations, then loads,
 * each group by priority (most important first), then proxy ops. */
typedef struct ages_stream_command {
    uint64_t payload;             /* cell or proxy payload from the layout */
    uint64_t key;                 /* cell key (for proxy ops: the proxy cell's key) */
    uint32_t op;                  /* AGES_STREAM_OP_* */
    uint32_t index;               /* cell index, or proxy index for PROXY_* ops */
    float    priority;            /* sort key, lower = more important */
    uint32_t flags;               /* AGES_STREAM_CMD_* */
} ages_stream_command;
AGES_ASSERT_SIZE(ages_stream_command, 32);

/* ages_stream_frame_result.flags */
#define AGES_STREAM_RESULT_QUERIED  (1u << 0) /* sources were re-queried this frame */
#define AGES_STREAM_RESULT_BLOCK    (1u << 1) /* host should block on loading (critical + blocking source) */
#define AGES_STREAM_RESULT_DEFERRED (1u << 2) /* commands view was full; the rest come next frame */

typedef struct ages_stream_frame_result {
    uint32_t size; uint32_t version;     /* in: sizeof, 1 */
    uint64_t command_count;              /* written to the commands view */
    uint32_t deferred_count;
    uint32_t loads_in_flight;
    uint32_t cells_wanted;
    uint32_t cells_loaded;               /* reported Loaded or Activated */
    uint32_t cells_activated;
    uint32_t proxies_visible;
    int32_t  performance;                /* AGES_STREAM_PERF_* */
    uint32_t flags;                      /* AGES_STREAM_RESULT_* */
    float    slow_ratio;                 /* lowest ratio among wanted-but-not-visible cells; >= 1 if none */
    uint32_t _pad0;
} ages_stream_frame_result;
AGES_ASSERT_SIZE(ages_stream_frame_result, 56);

/* ages_stream_cell_runtime.flags */
#define AGES_STREAM_CELLRT_PROXY_SHOWN (1u << 0) /* a proxy currently stands in for this cell */
#define AGES_STREAM_CELLRT_BLOCKING    (1u << 1)
#define AGES_STREAM_CELLRT_RETRYING    (1u << 2)

typedef struct ages_stream_cell_runtime {
    float    priority;            /* last sort key; +inf when not wanted */
    float    distance;            /* to the nearest source, host units; +inf if none */
    int32_t  current;             /* last reported state */
    int32_t  wanted;              /* state the policy wants */
    uint32_t pending_op;          /* AGES_STREAM_OP_* issued and not yet reported; 0 = none */
    uint32_t flags;               /* AGES_STREAM_CELLRT_* */
} ages_stream_cell_runtime;
AGES_ASSERT_SIZE(ages_stream_cell_runtime, 24);

/* ---- function table (ages_plugin_desc.api) ------------------------------------ */
/* MAIN: never concurrent with any other call into this system.
 * RANGE: job-safe over disjoint [begin, end); only between update_begin and update_end.
 * READ: concurrent with READ and RANGE calls. */
typedef struct ages_stream_api {
    uint32_t size; uint32_t version;     /* sizeof, AGES_STREAM_API_MINOR */

    /* READ. Defaults listed in ages_stream_config's comments. */
    ages_result (AGES_CALL *config_default)(ages_plugin_ctx* ctx, ages_stream_config* out);

    /* MAIN, offline. Clusters referenced objects, places clusters into grid cells,
     * splits cells per layer set, creates proxy cells. May use host parallel_for. */
    ages_result (AGES_CALL *generate)(ages_plugin_ctx* ctx, const ages_stream_gen_input* in,
                                      ages_stream_gen_output* out);

    /* MAIN, offline. Validates the desc and writes the cooked layout blob. */
    ages_result (AGES_CALL *layout_cook)(ages_plugin_ctx* ctx, const ages_stream_layout_desc* desc,
                                         const ages_writer* out);

    /* MAIN. Copies and validates a cooked layout (untrusted). asset_id is host-chosen
     * and is re-registered with the same id after a hot-swap. */
    ages_result (AGES_CALL *layout_register)(ages_plugin_ctx* ctx, uint64_t asset_id,
                                             const void* blob, uint64_t blob_size);
    /* MAIN. AGES_ERR_STATE while a world uses it. */
    ages_result (AGES_CALL *layout_unregister)(ages_plugin_ctx* ctx, uint64_t asset_id);

    /* MAIN */
    ages_result (AGES_CALL *world_create)(ages_plugin_ctx* ctx, const ages_stream_world_desc* desc,
                                          ages_stream_world* out_world);
    /* MAIN. Emits nothing; the host unloads what it loaded. */
    ages_result (AGES_CALL *world_destroy)(ages_plugin_ctx* ctx, ages_stream_world world);
    /* MAIN */
    ages_result (AGES_CALL *world_set_config)(ages_plugin_ctx* ctx, ages_stream_world world,
                                              const ages_stream_config* config);
    /* READ */
    ages_result (AGES_CALL *world_get_info)(ages_plugin_ctx* ctx, ages_stream_world world,
                                            ages_stream_world_info* out);

    /* MAIN. ages_stream_layer_state[]; takes effect at the next update_begin. */
    ages_result (AGES_CALL *layers_set_state)(ages_plugin_ctx* ctx, ages_stream_world world,
                                              ages_cview states);
    /* READ. int32_t effective state per layer, starting at `first`. */
    ages_result (AGES_CALL *layers_get_state)(ages_plugin_ctx* ctx, ages_stream_world world,
                                              uint32_t first, ages_view out_states);

    /* MAIN. ages_stream_cell_report[]. */
    ages_result (AGES_CALL *cells_report)(ages_plugin_ctx* ctx, ages_stream_world world,
                                          ages_cview reports);

    /* MAIN. sources: ages_stream_source[] (<= 64), shapes: ages_stream_shape[].
     * Copies both. *out_job_count = items for update_range (0 = nothing to query). */
    ages_result (AGES_CALL *update_begin)(ages_plugin_ctx* ctx, ages_stream_world world,
                                          const ages_stream_frame* frame, ages_cview sources,
                                          ages_cview shapes, uint32_t* out_job_count);
    /* RANGE. Exact source tests and priorities for candidate cells [begin, end).
     * worker_index < host worker_count(). Writes only per-candidate slots. */
    ages_result (AGES_CALL *update_range)(ages_plugin_ctx* ctx, ages_stream_world world,
                                          uint32_t begin, uint32_t end, uint32_t worker_index);
    /* MAIN. Must follow update_begin and every update_range call. commands:
     * ages_stream_command[], capacity world_info.max_commands never defers. */
    ages_result (AGES_CALL *update_end)(ages_plugin_ctx* ctx, ages_stream_world world,
                                        ages_view commands, ages_stream_frame_result* out);

    /* READ. ages_stream_cell_runtime[] starting at cell `first` (debugger, gizmos). */
    ages_result (AGES_CALL *cells_read)(ages_plugin_ctx* ctx, ages_stream_world world,
                                        uint32_t first, ages_view out_cells);
    /* READ. Text-free binary snapshot for the debugger (format in DESIGN §8). */
    ages_result (AGES_CALL *debug_snapshot)(ages_plugin_ctx* ctx, ages_stream_world world,
                                            const ages_writer* out);
} ages_stream_api;
AGES_ASSERT_SIZE(ages_stream_api, 144);

AGES_END_C

#endif /* AGES_STREAM_H */
