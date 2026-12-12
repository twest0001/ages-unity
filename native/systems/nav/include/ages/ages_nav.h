/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_nav.h - navigation: tiled navmesh with streaming and incremental rebuild,
 * batched path queries, nav links, path following, corridor and local avoidance.
 * Public C API of the `nav` system library.
 *
 * Awesome Game Engine Systems (AGES). Our own code (not Epic-derived): this header
 * is the contract. The navmesh is upstream Recast/Detour (zlib); following,
 * corridor, steering and avoidance maths are ported under systems/nav/epic/.
 * Design: docs/systems/nav/DESIGN.md. Follows the layout rule in ages_abi.h.
 * Port-lead owned: after the first release, changes are append-only (API minor).
 * Not yet compiled: sizes were computed by hand; if an assert fails, the struct
 * listing is authoritative and the lead fixes the number.
 *
 * The library decides; the engine moves. Per world, per frame:
 *   update_begin (MAIN)  the agents' real positions and velocities in
 *   update_range (RANGE) once per job, on engine worker threads
 *   update_end   (MAIN)  desired velocity per agent and events out
 *
 * Units and axes: positions, velocities and directions are host units in the
 * host's space (ages_space). Fields ending _m are metres (or m/s, m/s^2) and are
 * converted with ages_space.meters_per_unit. Angles are radians, times seconds.
 *
 * Threading follows ARCHITECTURE section 4, with one addition: while build_range
 * jobs are in flight, every MAIN call except build_end, build_cancel and
 * world_destroy of that build's world stays safe (a build owns its input).
 *
 * Agent and link handles are scoped to the world that made them; every call that
 * takes one also takes its world.
 *
 * RANGE entry points take nothing larger than 8 bytes by value.
 */
#ifndef AGES_NAV_H
#define AGES_NAV_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_NAV_API_MAJOR       1u
#define AGES_NAV_API_MINOR       0u
#define AGES_NAV_STATE_SCHEMA    1u          /* ages_plugin_desc.state_schema */
#define AGES_NAV_ASSET_VERSION   1u
#define AGES_NAV_STRUCT_VERSION  1u          /* `version` of every sized struct below */
#define AGES_NAV_ASSET_MAGIC     0x564E4741u /* "AGNV" */
#define AGES_NAV_DEBUG_MAGIC     0x444E4741u /* "AGND" */

AGES_DEFINE_HANDLE(ages_nav_world);
AGES_DEFINE_HANDLE(ages_nav_agent);
AGES_DEFINE_HANDLE(ages_nav_link);
AGES_DEFINE_HANDLE(ages_nav_build);

/* ---- limits (also answered by query()) ------------------------------------- */
#define AGES_NAV_MAX_WORLDS            64u   /* "max_worlds" */
#define AGES_NAV_MAX_AGENTS            65536u /* "max_agents", per world */
#define AGES_NAV_MAX_LINKS             65536u /* "max_links", per world */
#define AGES_NAV_MAX_PATH_POINTS       256u  /* "max_path_points", per agent */
#define AGES_NAV_MAX_WALL_EDGES        16u   /* "max_wall_edges", per agent */
#define AGES_NAV_MAX_FILTERS           8u    /* "max_filters", slots per world */
#define AGES_NAV_MAX_AVOID_PROFILES    8u    /* "max_avoid_profiles", slots per world */
#define AGES_NAV_MAX_AREAS             64u   /* "max_areas" */
#define AGES_NAV_MAX_EVENTS_PER_AGENT  4u    /* "max_events_per_agent", per frame */

#define AGES_NAV_AREA_NONE             0u    /* not walkable */
#define AGES_NAV_AREA_DEFAULT          1u    /* walkable; 2..63 are the project's */

/* ---- system errors ----------------------------------------------------------- */
#define AGES_NAV_ERR_NO_NAVMESH      -100    /* the world has no tiles */
#define AGES_NAV_ERR_BUILD_FAILED    -101    /* details in the host log */
#define AGES_NAV_ERR_TILE_LIMIT      -102    /* world_desc.max_tiles or polys exceeded */
#define AGES_NAV_ERR_SETTINGS        -103    /* asset or tile built with other settings */

/* ---- settings ---------------------------------------------------------------- */
/* One agent type. Defaults and ranges: settings_default (our own values). */
typedef struct ages_nav_settings {
    uint32_t size; uint32_t version;
    float    agent_radius_m;
    float    agent_height_m;
    float    agent_max_climb_m;
    float    agent_max_slope;        /* radians */
    float    cell_size_m;            /* voxel size on the ground plane */
    float    cell_height_m;          /* voxel size along up */
    int32_t  tile_cells;             /* tile edge, in cells */
    float    max_edge_len_m;
    float    max_edge_error;         /* in cells */
    float    min_region_area_m2;
    float    merge_region_area_m2;
    int32_t  verts_per_poly;         /* 3..6 */
    float    detail_sample_dist_m;
    float    detail_sample_error_m;
    uint32_t flags;                  /* reserved, 0 */
    uint32_t _pad0;
} ages_nav_settings;
AGES_ASSERT_SIZE(ages_nav_settings, 72);

typedef struct ages_nav_world_desc {
    uint32_t size; uint32_t version;
    ages_nav_settings settings;
    ages_vec3 origin;                /* tile (0,0) starts here */
    uint32_t max_tiles;              /* 0 = 1024 */
    uint32_t max_polys_per_tile;     /* 0 = 4096 */
    uint32_t max_agents;             /* 0 = 1024 */
    uint32_t max_links;              /* 0 = 1024 */
    uint32_t flags;                  /* reserved, 0 */
} ages_nav_world_desc;
AGES_ASSERT_SIZE(ages_nav_world_desc, 112);

typedef struct ages_nav_world_info {
    uint32_t size; uint32_t version;
    uint32_t tile_count;
    uint32_t poly_count;
    uint32_t agent_count;
    uint32_t link_count;
    uint32_t max_events;             /* capacity that never drops an event */
    uint32_t _pad0;
    uint64_t tile_bytes;
    uint64_t settings_hash;
    ages_vec3 bounds_min;
    ages_vec3 bounds_max;
} ages_nav_world_info;
AGES_ASSERT_SIZE(ages_nav_world_info, 72);

/* Which areas a query or agent may use, and what each costs per unit length. */
typedef struct ages_nav_filter {
    uint32_t size; uint32_t version;
    uint64_t include_areas;          /* bit n = area n */
    float    cost[64];               /* >= 1 */
} ages_nav_filter;
AGES_ASSERT_SIZE(ages_nav_filter, 272);

/* ---- tiles ------------------------------------------------------------------- */
typedef struct ages_nav_tile_coord {
    int32_t x;                       /* along ages_space.right */
    int32_t y;                       /* along ages_space.forward */
    int32_t layer;                   /* 0 in v1 */
    int32_t _pad0;
} ages_nav_tile_coord;
AGES_ASSERT_SIZE(ages_nav_tile_coord, 16);

#define AGES_NAV_TILE_ASSET    (1u << 0) /* from a registered asset; not saved in state */
#define AGES_NAV_TILE_DYNAMIC  (1u << 1) /* built at run time; saved in state */

typedef struct ages_nav_tile_info {
    ages_nav_tile_coord coord;
    uint32_t poly_count;
    uint32_t vert_count;
    uint32_t flags;                  /* AGES_NAV_TILE_* */
    uint32_t _pad0;
    uint64_t asset_id;               /* 0 for dynamic tiles */
    uint64_t data_bytes;
    ages_vec3 bounds_min;
    ages_vec3 bounds_max;
} ages_nav_tile_info;
AGES_ASSERT_SIZE(ages_nav_tile_info, 72);

/* One navmesh triangle, for drawing; indices into the same call's vertices. */
typedef struct ages_nav_triangle {
    uint32_t v0, v1, v2;
    uint32_t area;
} ages_nav_triangle;
AGES_ASSERT_SIZE(ages_nav_triangle, 16);

/* ---- cooked tile asset (untrusted; fully validated on register) -------------- */
/* Layout: header, tile_count x ages_nav_asset_tile, tile data (8-byte aligned).
 * crc32 covers every byte after the header. */
typedef struct ages_nav_asset_header {
    uint32_t magic;                  /* AGES_NAV_ASSET_MAGIC */
    uint32_t version;                /* AGES_NAV_ASSET_VERSION */
    uint32_t tile_count;
    uint32_t flags;
    uint64_t total_size;
    uint64_t settings_hash;
    ages_nav_settings settings;
    ages_vec3 origin;
    uint32_t crc32;
} ages_nav_asset_header;
AGES_ASSERT_SIZE(ages_nav_asset_header, 120);

typedef struct ages_nav_asset_tile {
    ages_nav_tile_coord coord;
    uint64_t offset;                 /* from the start of the blob */
    uint64_t size;
} ages_nav_asset_tile;
AGES_ASSERT_SIZE(ages_nav_asset_tile, 32);

/* ---- building ---------------------------------------------------------------- */
/* A convex box that sets the area of the walkable surface inside it. Only the
 * rotation about up is used. */
typedef struct ages_nav_area_volume {
    ages_vec3 center;
    ages_vec3 half_extents;
    ages_quat rot;
    uint32_t area;                   /* AGES_NAV_AREA_NONE cuts a hole */
    uint32_t _pad0;
} ages_nav_area_volume;
AGES_ASSERT_SIZE(ages_nav_area_volume, 48);

/* A triangle's front normal is normalize(cross(v1 - v0, v2 - v0)) computed on the
 * host's raw numbers; only triangles whose normal is within agent_max_slope of
 * up are walkable. Set FLIP_WINDING if the host's meshes are the other way. */
#define AGES_NAV_GEOM_FLIP_WINDING (1u << 0)

typedef struct ages_nav_geometry {
    uint32_t size; uint32_t version;
    ages_cview vertices;             /* ages_vec3 */
    ages_cview indices;              /* uint32_t, 3 per triangle */
    ages_cview areas;                /* uint32_t per triangle; empty = all DEFAULT */
    ages_cview volumes;              /* ages_nav_area_volume, applied in order */
    uint32_t flags;                  /* AGES_NAV_GEOM_* */
    uint32_t _pad0;
} ages_nav_geometry;
AGES_ASSERT_SIZE(ages_nav_geometry, 112);

typedef struct ages_nav_build_desc {
    uint32_t size; uint32_t version;
    ages_nav_world world;
    const ages_nav_geometry* geometry; /* copied by build_begin */
    ages_cview tiles;                /* ages_nav_tile_coord; one job per tile */
    uint32_t flags;                  /* reserved, 0 */
    uint32_t _pad0;
} ages_nav_build_desc;
AGES_ASSERT_SIZE(ages_nav_build_desc, 56);

typedef struct ages_nav_build_result {
    uint32_t size; uint32_t version;
    uint32_t tiles_built;            /* replaced or added */
    uint32_t tiles_empty;            /* removed: no walkable surface */
    uint32_t tiles_failed;           /* old tile kept */
    uint32_t paths_invalidated;
} ages_nav_build_result;
AGES_ASSERT_SIZE(ages_nav_build_result, 24);

/* ---- queries ----------------------------------------------------------------- */
#define AGES_NAV_QUERY_FAILED   -1
#define AGES_NAV_QUERY_OK        0
#define AGES_NAV_QUERY_PARTIAL   1           /* path: ends as close as it can */

#define AGES_NAV_PATH_ALLOW_PARTIAL (1u << 0)

typedef struct ages_nav_path_query {
    ages_vec3 start;
    ages_vec3 end;
    uint32_t filter_slot;
    uint32_t flags;                  /* AGES_NAV_PATH_* */
} ages_nav_path_query;
AGES_ASSERT_SIZE(ages_nav_path_query, 32);

#define AGES_NAV_POINT_LINK_ENTRY (1u << 0)  /* the next segment is a nav link */
#define AGES_NAV_POINT_LINK_EXIT  (1u << 1)

typedef struct ages_nav_path_point {
    ages_vec3 position;
    uint32_t flags;                  /* AGES_NAV_POINT_* */
    ages_nav_link link;              /* 0 unless LINK_ENTRY or LINK_EXIT */
} ages_nav_path_point;
AGES_ASSERT_SIZE(ages_nav_path_point, 24);

typedef struct ages_nav_path_result {
    int32_t  status;                 /* AGES_NAV_QUERY_* */
    uint32_t point_count;
    uint32_t first_point;            /* into the batch's points view */
    float    length;                 /* host units */
} ages_nav_path_result;
AGES_ASSERT_SIZE(ages_nav_path_result, 16);

/* Query i writes only results[i] and points[i*k .. i*k+k), where
 * k = points.count / queries.count (at least 2). */
typedef struct ages_nav_path_batch {
    uint32_t size; uint32_t version;
    ages_cview queries;              /* ages_nav_path_query */
    ages_view  results;              /* ages_nav_path_result */
    ages_view  points;               /* ages_nav_path_point */
} ages_nav_path_batch;
AGES_ASSERT_SIZE(ages_nav_path_batch, 80);

/* Nearest point on the navmesh within +/- extents. */
typedef struct ages_nav_point_query {
    ages_vec3 position;
    ages_vec3 extents;
    uint32_t filter_slot;
    uint32_t flags;
} ages_nav_point_query;
AGES_ASSERT_SIZE(ages_nav_point_query, 32);

typedef struct ages_nav_point_result {
    ages_vec3 position;
    int32_t  status;
    uint64_t poly;                   /* 0 if none; invalid after a tile change */
} ages_nav_point_result;
AGES_ASSERT_SIZE(ages_nav_point_result, 24);

/* Walk along the navmesh surface from start toward end until a boundary. */
typedef struct ages_nav_ray_query {
    ages_vec3 start;
    ages_vec3 end;
    uint32_t filter_slot;
    uint32_t flags;
} ages_nav_ray_query;
AGES_ASSERT_SIZE(ages_nav_ray_query, 32);

typedef struct ages_nav_ray_result {
    ages_vec3 position;              /* hit, or end */
    float    t;                      /* 1 = reached end */
    ages_vec3 normal;                /* of the boundary hit; zero if none */
    int32_t  status;
} ages_nav_ray_result;
AGES_ASSERT_SIZE(ages_nav_ray_result, 32);

typedef struct ages_nav_batch {
    uint32_t size; uint32_t version;
    ages_cview queries;              /* ages_nav_point_query or ages_nav_ray_query */
    ages_view  results;              /* the matching result struct */
} ages_nav_batch;
AGES_ASSERT_SIZE(ages_nav_batch, 56);

/* ---- links ------------------------------------------------------------------- */
#define AGES_NAV_LINK_BIDIRECTIONAL (1u << 0)
#define AGES_NAV_LINK_SMART         (1u << 1) /* the host performs the traversal */

typedef struct ages_nav_link_desc {
    uint32_t size; uint32_t version;
    ages_vec3 start;
    ages_vec3 end;
    float    radius_m;               /* snap distance at the endpoints */
    uint32_t flags;                  /* AGES_NAV_LINK_* */
    uint32_t area;
    uint32_t capacity;               /* agents on a smart link at once; 0 = unlimited */
    uint64_t user_data;
} ages_nav_link_desc;
AGES_ASSERT_SIZE(ages_nav_link_desc, 56);

/* ---- avoidance --------------------------------------------------------------- */
/* Force-based avoidance of other agents and of navmesh walls. Accelerations are
 * m/s^2. Fill with avoid_params_default, then override. */
typedef struct ages_nav_avoid_params {
    uint32_t size; uint32_t version;
    float detection_distance_m;
    float start_of_path_s;           /* fade-in time after starting to move */
    float end_of_path_s;             /* fade-out time before arriving */
    float start_of_path_scale;       /* 0..1 */
    float end_of_path_scale;         /* 0..1 */
    float standing_scale;            /* 0..1, toward agents that stand still */
    float static_clearance_scale;    /* 0..1, of radius: gaps not worth entering */
    float separation_radius_scale;
    float separation_accel;
    float separation_distance_m;
    float wall_separation_accel;
    float wall_separation_distance_m;
    float wall_behind_scale;         /* of radius */
    float predictive_time_s;
    float wall_predictive_time_s;
    float predictive_radius_scale;
    float predictive_distance_m;
    float wall_predictive_distance_m;
    float predictive_accel;
    float wall_predictive_accel;
} ages_nav_avoid_params;
AGES_ASSERT_SIZE(ages_nav_avoid_params, 88);

/* ---- agents ------------------------------------------------------------------ */
#define AGES_NAV_AGENT_AVOID      (1u << 0) /* steers around others and walls */
#define AGES_NAV_AGENT_OBSTACLE   (1u << 1) /* others steer around it */
#define AGES_NAV_AGENT_CORRIDOR   (1u << 2) /* keeps the look-ahead inside a corridor */

typedef struct ages_nav_agent_params {
    uint32_t size; uint32_t version;
    float    max_speed_m;
    float    max_accel_m;
    float    radius_m;               /* 0 = the world's agent_radius_m */
    float    acceptance_radius_m;    /* added to the radius */
    float    look_ahead_s;
    float    reaction_s;
    float    block_check_interval_s; /* 0 = no block detection */
    float    block_min_move_m;
    int32_t  block_sample_count;     /* 2..16 */
    uint32_t filter_slot;
    uint32_t flags;                  /* AGES_NAV_AGENT_* */
    uint32_t avoid_profile;          /* slot */
    uint64_t user_data;
} ages_nav_agent_params;
AGES_ASSERT_SIZE(ages_nav_agent_params, 64);

#define AGES_NAV_STATE_TELEPORTED (1u << 0) /* reset history; replan */

typedef struct ages_nav_agent_state {
    ages_nav_agent agent;
    ages_vec3 position;              /* feet */
    ages_vec3 velocity;
    uint32_t flags;                  /* AGES_NAV_STATE_* */
    uint32_t _pad0;
} ages_nav_agent_state;
AGES_ASSERT_SIZE(ages_nav_agent_state, 40);

#define AGES_NAV_MOVE_ALLOW_PARTIAL  (1u << 0)
#define AGES_NAV_MOVE_STOP_AT_GOAL   (1u << 1) /* slow down and stand; else keep speed */

typedef struct ages_nav_move {
    ages_nav_agent agent;
    ages_vec3 goal;
    uint32_t flags;                  /* AGES_NAV_MOVE_* */
    float    acceptance_radius_m;    /* 0 = from the agent's params */
    uint32_t _pad0;
} ages_nav_move;
AGES_ASSERT_SIZE(ages_nav_move, 32);

#define AGES_NAV_STATUS_IDLE    0
#define AGES_NAV_STATUS_WAITING 1    /* a path is pending */
#define AGES_NAV_STATUS_PAUSED  2    /* on a smart link */
#define AGES_NAV_STATUS_MOVING  3

#define AGES_NAV_RESULT_NONE     0
#define AGES_NAV_RESULT_SUCCESS  1
#define AGES_NAV_RESULT_BLOCKED  2
#define AGES_NAV_RESULT_OFF_PATH 3
#define AGES_NAV_RESULT_ABORTED  4
#define AGES_NAV_RESULT_INVALID  5   /* no path */

typedef struct ages_nav_agent_output {
    ages_nav_agent agent;
    ages_vec3 desired_velocity;      /* host units/s */
    ages_vec3 facing;                /* unit; zero = keep */
    int32_t  status;                 /* AGES_NAV_STATUS_* */
    int32_t  result;                 /* AGES_NAV_RESULT_*, of the last finished move */
    float    distance_to_goal;       /* along the path, host units */
    uint32_t path_revision;
    uint64_t poly;
    uint64_t user_data;
} ages_nav_agent_output;
AGES_ASSERT_SIZE(ages_nav_agent_output, 64);

#define AGES_NAV_EVENT_PATH_FOUND    1
#define AGES_NAV_EVENT_PATH_FAILED   2
#define AGES_NAV_EVENT_ARRIVED       3
#define AGES_NAV_EVENT_BLOCKED       4
#define AGES_NAV_EVENT_OFF_NAVMESH   5
#define AGES_NAV_EVENT_LINK_REACHED  6  /* pos_a entry, pos_b exit; call agents_finish_link */
#define AGES_NAV_EVENT_LINK_LOST     7  /* the link was removed or disabled */
#define AGES_NAV_EVENT_ABORTED       8

typedef struct ages_nav_event {
    int32_t  type;                   /* AGES_NAV_EVENT_* */
    uint32_t flags;
    ages_nav_agent agent;
    ages_nav_link link;
    ages_vec3 pos_a;
    ages_vec3 pos_b;
    uint64_t user_data;              /* the link's for LINK_*, else the agent's */
} ages_nav_event;
AGES_ASSERT_SIZE(ages_nav_event, 56);

/* ---- frame ------------------------------------------------------------------- */
typedef struct ages_nav_frame {
    uint32_t size; uint32_t version;
    float    dt;
    uint32_t max_path_requests;      /* new paths this frame; 0 = 64 */
    uint32_t flags;                  /* reserved, 0 */
    uint32_t _pad0;
} ages_nav_frame;
AGES_ASSERT_SIZE(ages_nav_frame, 24);

typedef struct ages_nav_frame_result {
    uint32_t size; uint32_t version;
    uint32_t outputs_written;
    uint32_t events_written;
    uint32_t events_dropped;
    uint32_t paths_pending;
} ages_nav_frame_result;
AGES_ASSERT_SIZE(ages_nav_frame_result, 24);

/* ---- debugging --------------------------------------------------------------- */
/* A corridor cross-section. */
typedef struct ages_nav_corridor_slice {
    ages_vec3 left;
    ages_vec3 right;
} ages_nav_corridor_slice;
AGES_ASSERT_SIZE(ages_nav_corridor_slice, 24);

/* debug_snapshot: ages_nav_debug_header, then agent_count records. */
typedef struct ages_nav_debug_header {
    uint32_t magic;                  /* AGES_NAV_DEBUG_MAGIC */
    uint32_t version;
    uint32_t agent_count;
    uint32_t record_size;            /* readers step by this */
} ages_nav_debug_header;
AGES_ASSERT_SIZE(ages_nav_debug_header, 16);

typedef struct ages_nav_debug_agent {
    ages_nav_agent agent;
    ages_vec3 steer_accel;           /* host units/s^2 */
    ages_vec3 separation_accel;
    ages_vec3 predictive_accel;
    ages_vec3 wall_accel;
    int32_t  status;
    uint32_t wall_edge_count;
} ages_nav_debug_agent;
AGES_ASSERT_SIZE(ages_nav_debug_agent, 64);

/* ---- function table ---------------------------------------------------------- */
typedef struct ages_nav_api {
    uint32_t size; uint32_t version;     /* sizeof, AGES_NAV_API_MINOR */

    /* READ */
    ages_result (AGES_CALL *settings_default)(ages_plugin_ctx* ctx, ages_nav_settings* out);
    /* READ */
    ages_result (AGES_CALL *avoid_params_default)(ages_plugin_ctx* ctx, ages_nav_avoid_params* out);
    /* READ */
    ages_result (AGES_CALL *agent_params_default)(ages_plugin_ctx* ctx, ages_nav_agent_params* out);
    /* READ. All areas, cost 1. */
    ages_result (AGES_CALL *filter_default)(ages_plugin_ctx* ctx, ages_nav_filter* out);

    /* MAIN */
    ages_result (AGES_CALL *world_create)(ages_plugin_ctx* ctx, const ages_nav_world_desc* desc,
                                          ages_nav_world* out_world);
    /* MAIN. Destroys its agents and links. */
    ages_result (AGES_CALL *world_destroy)(ages_plugin_ctx* ctx, ages_nav_world world);
    /* READ */
    ages_result (AGES_CALL *world_get_info)(ages_plugin_ctx* ctx, ages_nav_world world,
                                            ages_nav_world_info* out);
    /* MAIN */
    ages_result (AGES_CALL *world_set_filter)(ages_plugin_ctx* ctx, ages_nav_world world,
                                              uint32_t slot, const ages_nav_filter* filter);
    /* MAIN */
    ages_result (AGES_CALL *world_set_avoid_profile)(ages_plugin_ctx* ctx, ages_nav_world world,
                                                     uint32_t slot, const ages_nav_avoid_params* params);

    /* MAIN. Copies and validates a cooked tile blob. asset_id is host-chosen and is
     * re-registered with the same id after a hot-swap. */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, uint64_t asset_id,
                                            const void* blob, uint64_t blob_size);
    /* MAIN. AGES_ERR_STATE while a world uses it. */
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, uint64_t asset_id);
    /* MAIN. coords: ages_nav_tile_coord, empty = every tile in the asset. */
    ages_result (AGES_CALL *world_add_asset_tiles)(ages_plugin_ctx* ctx, ages_nav_world world,
                                                   uint64_t asset_id, ages_cview coords);
    /* MAIN. coords: ages_nav_tile_coord. */
    ages_result (AGES_CALL *world_remove_tiles)(ages_plugin_ctx* ctx, ages_nav_world world,
                                                ages_cview coords);
    /* MAIN, offline. Writes every tile of the world as a cooked blob. */
    ages_result (AGES_CALL *world_cook)(ages_plugin_ctx* ctx, ages_nav_world world,
                                        const ages_writer* out);
    /* READ. Grid coordinates (built or not) of the tiles that overlap a box.
     * *out_count is the full count, also when the result is
     * AGES_ERR_BUFFER_TOO_SMALL. */
    ages_result (AGES_CALL *tiles_in_bounds)(ages_plugin_ctx* ctx, ages_nav_world world,
                                             const ages_vec3* min, const ages_vec3* max,
                                             ages_view out_coords, uint32_t* out_count);
    /* READ. ages_nav_tile_info starting at tile `first`. */
    ages_result (AGES_CALL *tiles_read)(ages_plugin_ctx* ctx, ages_nav_world world,
                                        uint32_t first, ages_view out_tiles, uint32_t* out_count);

    /* MAIN. Copies the input. *out_job_count = desc->tiles.count. */
    ages_result (AGES_CALL *build_begin)(ages_plugin_ctx* ctx, const ages_nav_build_desc* desc,
                                         ages_nav_build* out_build, uint32_t* out_job_count);
    /* RANGE. Voxelises and meshes tiles [begin, end) into the build's own storage. */
    ages_result (AGES_CALL *build_range)(ages_plugin_ctx* ctx, ages_nav_build build,
                                         uint32_t begin, uint32_t end, uint32_t worker_index);
    /* MAIN. Must follow every build_range call. Swaps the tiles in, reconnects
     * links, marks crossing paths for replanning and destroys the build. */
    ages_result (AGES_CALL *build_end)(ages_plugin_ctx* ctx, ages_nav_build build,
                                       ages_nav_build_result* out);
    /* MAIN. Only when no build_range is in flight. */
    ages_result (AGES_CALL *build_cancel)(ages_plugin_ctx* ctx, ages_nav_build build);

    /* RANGE over query indices [begin, end). */
    ages_result (AGES_CALL *query_paths)(ages_plugin_ctx* ctx, ages_nav_world world,
                                         const ages_nav_path_batch* batch,
                                         uint32_t begin, uint32_t end, uint32_t worker_index);
    /* RANGE */
    ages_result (AGES_CALL *query_points)(ages_plugin_ctx* ctx, ages_nav_world world,
                                          const ages_nav_batch* batch,
                                          uint32_t begin, uint32_t end, uint32_t worker_index);
    /* RANGE */
    ages_result (AGES_CALL *query_rays)(ages_plugin_ctx* ctx, ages_nav_world world,
                                        const ages_nav_batch* batch,
                                        uint32_t begin, uint32_t end, uint32_t worker_index);

    /* MAIN */
    ages_result (AGES_CALL *link_add)(ages_plugin_ctx* ctx, ages_nav_world world,
                                      const ages_nav_link_desc* desc, ages_nav_link* out_link);
    /* MAIN */
    ages_result (AGES_CALL *link_remove)(ages_plugin_ctx* ctx, ages_nav_world world,
                                         ages_nav_link link);
    /* MAIN */
    ages_result (AGES_CALL *link_set_enabled)(ages_plugin_ctx* ctx, ages_nav_world world,
                                              ages_nav_link link, uint32_t enabled);

    /* MAIN */
    ages_result (AGES_CALL *agent_add)(ages_plugin_ctx* ctx, ages_nav_world world,
                                       const ages_nav_agent_params* params,
                                       const ages_vec3* position, ages_nav_agent* out_agent);
    /* MAIN */
    ages_result (AGES_CALL *agent_remove)(ages_plugin_ctx* ctx, ages_nav_world world,
                                          ages_nav_agent agent);
    /* MAIN */
    ages_result (AGES_CALL *agent_set_params)(ages_plugin_ctx* ctx, ages_nav_world world,
                                              ages_nav_agent agent,
                                              const ages_nav_agent_params* params);
    /* MAIN. ages_nav_move[]. The path is found in a later update_range. */
    ages_result (AGES_CALL *agents_move)(ages_plugin_ctx* ctx, ages_nav_world world,
                                         ages_cview moves);
    /* MAIN. ages_nav_agent[]. */
    ages_result (AGES_CALL *agents_stop)(ages_plugin_ctx* ctx, ages_nav_world world,
                                         ages_cview agents);
    /* MAIN. Ends a smart-link traversal; success = 0 aborts the move. */
    ages_result (AGES_CALL *agents_finish_link)(ages_plugin_ctx* ctx, ages_nav_world world,
                                                ages_nav_agent agent, uint32_t success);

    /* MAIN. states: ages_nav_agent_state[]; agents not listed keep their last
     * state. *out_job_count = items for update_range (one per agent). Until
     * update_end, adding, removing or commanding agents and links returns
     * AGES_ERR_STATE. */
    ages_result (AGES_CALL *update_begin)(ages_plugin_ctx* ctx, ages_nav_world world,
                                          const ages_nav_frame* frame, ages_cview states,
                                          uint32_t* out_job_count);
    /* RANGE. Paths, following, corridor and avoidance for agents [begin, end).
     * Reads the begin-of-frame snapshot; writes only per-agent slots. */
    ages_result (AGES_CALL *update_range)(ages_plugin_ctx* ctx, ages_nav_world world,
                                          uint32_t begin, uint32_t end, uint32_t worker_index);
    /* MAIN. outputs: ages_nav_agent_output[] (capacity >= agent_count), in agent
     * id order. events: ages_nav_event[] (capacity world_info.max_events). */
    ages_result (AGES_CALL *update_end)(ages_plugin_ctx* ctx, ages_nav_world world,
                                        ages_view outputs, ages_view events,
                                        ages_nav_frame_result* out);

    /* READ. ages_nav_path_point[] of the agent's remaining path. */
    ages_result (AGES_CALL *agent_read_path)(ages_plugin_ctx* ctx, ages_nav_world world,
                                             ages_nav_agent agent, ages_view out_points,
                                             uint32_t* out_count);
    /* READ. ages_nav_corridor_slice[]. */
    ages_result (AGES_CALL *agent_read_corridor)(ages_plugin_ctx* ctx, ages_nav_world world,
                                                 ages_nav_agent agent, ages_view out_slices,
                                                 uint32_t* out_count);
    /* READ. Writes ages_nav_debug_header and records. */
    ages_result (AGES_CALL *debug_snapshot)(ages_plugin_ctx* ctx, ages_nav_world world,
                                            const ages_writer* out);
    /* READ. The surface of one built tile for gizmos: vertices (ages_vec3) and
     * triangles (ages_nav_triangle). Counts are always set; pass empty views to
     * size them. AGES_ERR_NOT_FOUND if the tile is not in the world. */
    ages_result (AGES_CALL *tile_read_mesh)(ages_plugin_ctx* ctx, ages_nav_world world,
                                            const ages_nav_tile_coord* coord,
                                            ages_view out_vertices, ages_view out_triangles,
                                            uint32_t* out_vertex_count, uint32_t* out_triangle_count);
} ages_nav_api;
AGES_ASSERT_SIZE(ages_nav_api, 320);

AGES_END_C

#endif /* AGES_NAV_H */
