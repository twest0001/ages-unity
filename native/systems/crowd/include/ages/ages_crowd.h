/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_crowd.h - crowds on a lane graph: lane shapes are cooked into a graph,
 * agents walk it, avoid each other and are sorted into levels of detail.
 * Public C API of the "crowd" system library. Design: docs/systems/crowd/DESIGN.md.
 *
 * Engine-neutral. Every vector is in the host's space and every length in host
 * units. "Up" is ages_space.up; ground-plane work projects onto the plane normal
 * to it. LEFT and RIGHT are as seen facing along a lane with space.up up. An
 * agent's rotation maps space.forward onto its facing direction.
 *
 * Threading (docs/ARCHITECTURE.md section 4):
 *   MAIN  never concurrent with any other call into this system;
 *   READ  concurrent with other READ and RANGE calls;
 *   RANGE job-safe over a disjoint range of agent slots.
 *
 * Every table function takes the plugin context first and returns ages_result.
 *
 * One frame:
 *   step_begin -> lod_range* -> lod_commit -> follow_range* -> (all done)
 *   -> steer_range* -> (all done) -> move_range* -> step_end
 * Each RANGE phase covers [0, slot_count) from step_begin exactly once, in any
 * split and order; a phase starts only after the previous one has finished.
 * `step` does all of it on the calling thread. Results do not depend on which
 * path is used. Between step_begin and step_end only READ calls, the phase calls
 * and write_poses_range are allowed (others: AGES_CROWD_ERR_PHASE).
 */
#ifndef AGES_CROWD_H
#define AGES_CROWD_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_CROWD_API_MAJOR 1u
#define AGES_CROWD_API_MINOR 0u
#define AGES_CROWD_STATE_SCHEMA 1u
#define AGES_CROWD_GRAPH_VERSION 1u /* cooked graph blob */

/* System errors. */
#define AGES_CROWD_ERR_NO_PATH -100
#define AGES_CROWD_ERR_PHASE   -101 /* frame pipeline called out of order */

/* Limits (also answered by desc->query). */
#define AGES_CROWD_MAX_WORLDS 16u
#define AGES_CROWD_MAX_AGENTS 262144u
#define AGES_CROWD_MAX_OBSTACLES 4096u
#define AGES_CROWD_MAX_VIEWERS 8u
#define AGES_CROWD_MAX_LANES 1048576u
#define AGES_CROWD_MAX_POINTS 16777216u
#define AGES_CROWD_MAX_LANES_PER_PROFILE 16u
#define AGES_CROWD_MAX_POINTS_PER_SHAPE 1024u
#define AGES_CROWD_LOD_COUNT 4

#define AGES_CROWD_NO_LANE 0xFFFFFFFFu

AGES_DEFINE_HANDLE(ages_crowd_world);
AGES_DEFINE_HANDLE(ages_crowd_agent);

/* ---- lane graph authoring ------------------------------------------------ */

#define AGES_CROWD_LANE_NONE     0u /* spacer: takes width, makes no lane */
#define AGES_CROWD_LANE_FORWARD  1u /* along the shape's point order */
#define AGES_CROWD_LANE_BACKWARD 2u

/* Tags are 32-bit masks; the host names the bits. A filter passes a mask when
 * (any == 0 or mask & any) and (mask & all) == all and (mask & none) == 0. */
typedef struct ages_crowd_tag_filter {
    uint32_t any;
    uint32_t all;
    uint32_t none;
} ages_crowd_tag_filter;
AGES_ASSERT_SIZE(ages_crowd_tag_filter, 12);

typedef struct ages_crowd_lane_desc {
    float width;        /* > 0 */
    uint32_t direction; /* AGES_CROWD_LANE_* */
    uint32_t tags;
} ages_crowd_lane_desc;
AGES_ASSERT_SIZE(ages_crowd_lane_desc, 12);

/* Lanes of a profile are ordered from right to left, facing along the shape,
 * and centred on the shape's line. */
typedef struct ages_crowd_lane_profile {
    uint32_t first_lane; /* into ages_crowd_graph_desc.lanes */
    uint32_t lane_count; /* 1..AGES_CROWD_MAX_LANES_PER_PROFILE */
} ages_crowd_lane_profile;
AGES_ASSERT_SIZE(ages_crowd_lane_profile, 8);

#define AGES_CROWD_SHAPE_SPLINE  0u /* an open or closed run of lanes */
#define AGES_CROWD_SHAPE_POLYGON 1u /* an intersection: milestone 2 (AGES_ERR_UNSUPPORTED before) */

#define AGES_CROWD_SHAPE_CLOSED          1u /* spline only: last point joins the first */
#define AGES_CROWD_SHAPE_REVERSE_PROFILE 2u

typedef struct ages_crowd_shape {
    uint32_t type;        /* AGES_CROWD_SHAPE_* */
    uint32_t profile;     /* into profiles */
    uint32_t first_point; /* into points */
    uint32_t point_count; /* >= 2 (spline), >= 3 (polygon) */
    uint32_t tags;        /* zone tags, ORed into every lane's tags */
    uint32_t flags;       /* AGES_CROWD_SHAPE_* flags */
} ages_crowd_shape;
AGES_ASSERT_SIZE(ages_crowd_shape, 24);

#define AGES_CROWD_POINT_SHARP  0u /* handles ignored */
#define AGES_CROWD_POINT_BEZIER 1u

#define AGES_CROWD_POINT_REVERSE_PROFILE 1u /* polygon points only */

/* One control point. A segment is the cubic Bezier
 * p0, p0 + out0, p1 + in1, p1. A zero `up` means space.up. */
typedef struct ages_crowd_shape_point {
    ages_vec3 position;
    float turn_radius;      /* polygon points: inner turn radius; 0 = default */
    ages_vec3 in_tangent;   /* handle offset towards the previous point */
    uint32_t type;          /* AGES_CROWD_POINT_* */
    ages_vec3 out_tangent;  /* handle offset towards the next point */
    uint32_t profile;       /* polygon points: lane profile; AGES_CROWD_NO_LANE = the shape's */
    ages_vec3 up;
    uint32_t flags;         /* AGES_CROWD_POINT_* flags */
} ages_crowd_shape_point;
AGES_ASSERT_SIZE(ages_crowd_shape_point, 64);

typedef struct ages_crowd_graph_desc {
    uint32_t size; uint32_t version; /* AGES_CROWD_GRAPH_DESC_VERSION */
    const ages_crowd_lane_desc* lanes;
    const ages_crowd_lane_profile* profiles;
    const ages_crowd_shape* shapes;
    const ages_crowd_shape_point* points;
    uint32_t lane_count;
    uint32_t profile_count;
    uint32_t shape_count;
    uint32_t point_count;
    float tessellation_tolerance; /* max distance between curve and polyline; 0 = default */
    float snap_distance;          /* lane ends closer than this are linked; 0 = default */
    float snap_angle;             /* radians between end directions; 0 = default */
    uint32_t _pad0;
} ages_crowd_graph_desc;
#define AGES_CROWD_GRAPH_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_crowd_graph_desc, 72);

/* The caller sets size and version. */
typedef struct ages_crowd_graph_info {
    uint32_t size; uint32_t version; /* AGES_CROWD_GRAPH_INFO_VERSION */
    uint32_t zone_count;             /* one zone per shape, in shape order */
    uint32_t lane_count;
    uint32_t point_count;
    uint32_t link_count;
    ages_vec3 bounds_min;
    ages_vec3 bounds_max;
} ages_crowd_graph_info;
#define AGES_CROWD_GRAPH_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_crowd_graph_info, 48);

/* ---- lane graph queries -------------------------------------------------- */

typedef struct ages_crowd_lane_ref {
    uint32_t lane;
    float distance; /* along the lane, clamped to [0, length] */
} ages_crowd_lane_ref;
AGES_ASSERT_SIZE(ages_crowd_lane_ref, 8);

typedef struct ages_crowd_lane_location {
    uint32_t lane;     /* AGES_CROWD_NO_LANE = nothing found */
    float distance;
    ages_vec3 position;
    ages_vec3 direction; /* unit, direction of travel */
    ages_vec3 up;
    float distance_sq;   /* from the query position; 0 for lane_locations */
} ages_crowd_lane_location;
AGES_ASSERT_SIZE(ages_crowd_lane_location, 48);

typedef struct ages_crowd_lane_info {
    uint32_t zone;
    float width;
    float length;
    uint32_t tags;
    uint32_t point_count;
    uint32_t link_count;
    uint32_t start_entry; /* lanes sharing an entry id meet at that end */
    uint32_t end_entry;
} ages_crowd_lane_info;
AGES_ASSERT_SIZE(ages_crowd_lane_info, 32);

#define AGES_CROWD_LINK_OUTGOING 1u /* continues from this lane's end */
#define AGES_CROWD_LINK_INCOMING 2u /* leads into this lane's start */
#define AGES_CROWD_LINK_ADJACENT 4u /* side by side in the same zone */

#define AGES_CROWD_LINK_LEFT      1u /* adjacent links only */
#define AGES_CROWD_LINK_RIGHT     2u
#define AGES_CROWD_LINK_SPLITTING 4u
#define AGES_CROWD_LINK_MERGING   8u
#define AGES_CROWD_LINK_OPPOSITE  16u

typedef struct ages_crowd_link {
    uint32_t lane;
    uint32_t type;  /* AGES_CROWD_LINK_OUTGOING / INCOMING / ADJACENT */
    uint32_t flags; /* side flags */
} ages_crowd_link;
AGES_ASSERT_SIZE(ages_crowd_link, 12);

/* ---- agent types and LOD ------------------------------------------------- */

#define AGES_CROWD_LOD_HIGH   0
#define AGES_CROWD_LOD_MEDIUM 1
#define AGES_CROWD_LOD_LOW    2
#define AGES_CROWD_LOD_OFF    3

/* What the host should show for an agent. */
#define AGES_CROWD_REP_NONE       0u
#define AGES_CROWD_REP_ACTOR_HIGH 1u /* full object */
#define AGES_CROWD_REP_ACTOR_LOW  2u /* cheap object */
#define AGES_CROWD_REP_INSTANCE   3u /* instanced mesh */

#define AGES_CROWD_VIS_UNKNOWN 0u
#define AGES_CROWD_VIS_VISIBLE 1u
#define AGES_CROWD_VIS_FRUSTUM_CULLED  2u
#define AGES_CROWD_VIS_DISTANCE_CULLED 3u

typedef struct ages_crowd_viewer {
    ages_vec3 position;
    float half_fov_x;    /* radians */
    ages_vec3 forward;
    float half_fov_y;
    ages_vec3 up;
    float far_distance;  /* 0 = unlimited */
} ages_crowd_viewer;
AGES_ASSERT_SIZE(ages_crowd_viewer, 48);

typedef struct ages_crowd_lod_params {
    uint32_t size; uint32_t version; /* AGES_CROWD_LOD_PARAMS_VERSION */
    float distance[4];         /* distance where each LOD begins; distance[0] = 0, ascending */
    float visible_distance[4]; /* the same for agents inside a view frustum */
    uint32_t max_count[4];     /* per LOD, 0 = unlimited; overflow demotes the farthest */
    float tick_interval[4];    /* seconds between updates per LOD, 0 = every frame */
    float hysteresis_ratio;    /* extra distance before leaving a LOD, e.g. 0.1 */
    float frustum_distance;    /* outside the frustum but this close still counts as visible */
    float frustum_hysteresis;
    uint32_t flags;            /* reserved, 0 */
} ages_crowd_lod_params;
#define AGES_CROWD_LOD_PARAMS_VERSION 1u
AGES_ASSERT_SIZE(ages_crowd_lod_params, 88);

/* Avoidance of moving agents. Names follow the quantities, defaults come from
 * default_agent_type. */
typedef struct ages_crowd_avoidance {
    float detection_distance;
    float start_of_path_duration;
    float end_of_path_duration;
    float start_of_path_scale;
    float end_of_path_scale;
    float standing_obstacle_scale;
    float static_obstacle_clearance_scale;
    float separation_radius_scale;
    float separation_stiffness;
    float separation_distance;
    float edge_separation_stiffness;
    float edge_separation_distance;
    float edge_behind_distance_scale;
    float predictive_time;
    float edge_predictive_time;
    float predictive_radius_scale;
    float predictive_distance;
    float edge_predictive_distance;
    float predictive_stiffness;
    float edge_predictive_stiffness;
} ages_crowd_avoidance;
AGES_ASSERT_SIZE(ages_crowd_avoidance, 80);

/* Standing agents: where they settle and how they step aside. */
typedef struct ages_crowd_standing {
    float detection_distance;
    float max_deviation;
    float reaction_time;
    float slowdown_radius;
    float max_speed;
    float max_acceleration;
    float velocity_damping_time;
    float separation_radius_scale;
    float separation_distance;
    float separation_stiffness;
    float moving_avoidance_scale;
    float moving_directional_scale;
    float moving_personal_space_scale;
    float target_move_threshold;
    float target_move_threshold_variance;
    float low_speed_threshold;
    float target_speed_hysteresis_scale;
    float target_selection_cooldown;
    float target_selection_cooldown_variance;
    float dead_zone_radius;
} ages_crowd_standing;
AGES_ASSERT_SIZE(ages_crowd_standing, 80);

#define AGES_CROWD_TYPE_SPEED_VARIANCE     1u
#define AGES_CROWD_TYPE_AVOIDANCE          2u
#define AGES_CROWD_TYPE_STANDING_AVOIDANCE 4u
#define AGES_CROWD_TYPE_LANE_EVENTS        8u  /* emit LANE_CHANGED */
#define AGES_CROWD_TYPE_WAIT_SLOTS         16u /* queue at closed crossings */

typedef struct ages_crowd_agent_type {
    uint32_t size; uint32_t version; /* AGES_CROWD_AGENT_TYPE_VERSION */
    float radius;
    float walk_speed;
    float speed_variance;       /* fraction of walk_speed, [0, 1) */
    float max_speed;
    float max_acceleration;
    float reaction_time;
    float look_ahead_time;
    float prevent_slowdown_distance;
    float orientation_smoothing_time;
    float orientation_lookahead_time;
    float wander_distance;      /* length of one wander step */
    float wander_distance_deviation;
    uint32_t flags;             /* AGES_CROWD_TYPE_* */
    uint32_t lod_representation[4]; /* AGES_CROWD_REP_* per LOD */
    ages_crowd_tag_filter lane_filter; /* lanes this type may walk */
    ages_crowd_avoidance avoidance;
    ages_crowd_standing standing;
} ages_crowd_agent_type;
#define AGES_CROWD_AGENT_TYPE_VERSION 1u
AGES_ASSERT_SIZE(ages_crowd_agent_type, 248);

/* ---- world and agents ---------------------------------------------------- */

typedef struct ages_crowd_world_desc {
    uint32_t size; uint32_t version; /* AGES_CROWD_WORLD_DESC_VERSION */
    uint64_t graph_id;          /* a registered graph */
    uint64_t seed;
    uint32_t agent_capacity;    /* 1..AGES_CROWD_MAX_AGENTS; fixed for the world's life */
    uint32_t obstacle_capacity; /* 0 = default */
    uint32_t event_capacity;    /* 0 = default */
    float cell_size;            /* neighbour grid cell, 0 = default */
} ages_crowd_world_desc;
#define AGES_CROWD_WORLD_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_crowd_world_desc, 40);

#define AGES_CROWD_GOAL_STAND      0u
#define AGES_CROWD_GOAL_WANDER     1u /* keep walking, choosing lanes at random by weight */
#define AGES_CROWD_GOAL_LANE_POINT 2u /* walk to (lane, distance): milestone 2 */

typedef struct ages_crowd_goal {
    uint32_t kind;       /* AGES_CROWD_GOAL_* */
    uint32_t lane;       /* LANE_POINT only */
    float distance;      /* LANE_POINT only */
    float desired_speed; /* 0 = the type's walk speed */
} ages_crowd_goal;
AGES_ASSERT_SIZE(ages_crowd_goal, 16);

typedef struct ages_crowd_agent_desc {
    uint64_t type_id;
    uint64_t user;      /* host value, returned in states and events */
    ages_vec3 position; /* used to find the lane when lane == AGES_CROWD_NO_LANE */
    float _pad0;
    uint32_t lane;
    float distance;
    ages_crowd_goal goal;
} ages_crowd_agent_desc;
AGES_ASSERT_SIZE(ages_crowd_agent_desc, 56);

#define AGES_CROWD_AGENT_ALIVE    1u
#define AGES_CROWD_AGENT_OFF_LANE 2u
#define AGES_CROWD_AGENT_WAITING  4u
#define AGES_CROWD_AGENT_STANDING 8u
#define AGES_CROWD_AGENT_FLEEING  16u
#define AGES_CROWD_AGENT_ARRIVED  32u

typedef struct ages_crowd_agent_state {
    ages_crowd_agent agent;
    uint64_t user;
    uint32_t slot;
    uint32_t flags;          /* AGES_CROWD_AGENT_*; 0 for a stale handle */
    uint32_t lod;
    uint32_t representation;
    uint32_t visibility;     /* AGES_CROWD_VIS_* */
    uint32_t lane;
    float distance;
    float speed;
    ages_vec3 position;
    ages_vec3 velocity;
    ages_quat rotation;
} ages_crowd_agent_state;
AGES_ASSERT_SIZE(ages_crowd_agent_state, 88);

/* Per-slot companion of the pose written by write_poses_range. */
typedef struct ages_crowd_slot_info {
    uint32_t flags;          /* AGES_CROWD_AGENT_*; 0 = empty slot */
    uint32_t lod;
    uint32_t representation;
    uint32_t generation;     /* changes when the slot is reused */
} ages_crowd_slot_info;
AGES_ASSERT_SIZE(ages_crowd_slot_info, 16);

/* A moving thing the library does not drive (player, vehicle). Agents avoid it. */
typedef struct ages_crowd_obstacle {
    uint64_t id;
    ages_vec3 position;
    float radius;
    ages_vec3 velocity;
    uint32_t _pad0;
} ages_crowd_obstacle;
AGES_ASSERT_SIZE(ages_crowd_obstacle, 40);

/* A danger: nearby agents flee along lanes until it expires (milestone 3). */
typedef struct ages_crowd_disturbance {
    ages_vec3 position;
    float radius;
    float duration; /* seconds */
    uint32_t _pad0;
} ages_crowd_disturbance;
AGES_ASSERT_SIZE(ages_crowd_disturbance, 24);

#define AGES_CROWD_EVENT_LANE_CHANGED 1u /* lane = the new lane */
#define AGES_CROWD_EVENT_ARRIVED      2u /* a LANE_POINT goal was reached */
#define AGES_CROWD_EVENT_WAIT_BEGIN   3u /* lane = the closed lane */
#define AGES_CROWD_EVENT_WAIT_END     4u
#define AGES_CROWD_EVENT_GOAL_FAILED  5u /* no path, or no lane to continue on */

typedef struct ages_crowd_event {
    uint32_t kind; /* AGES_CROWD_EVENT_* */
    uint32_t lane;
    ages_crowd_agent agent;
    uint64_t user;
} ages_crowd_event;
AGES_ASSERT_SIZE(ages_crowd_event, 24);

typedef struct ages_crowd_world_stats {
    uint32_t size; uint32_t version; /* AGES_CROWD_WORLD_STATS_VERSION */
    uint32_t agents;
    uint32_t slot_high_water;
    uint32_t waiting;
    uint32_t events_dropped;         /* since the world was created */
    uint32_t lod_count[4];
    uint32_t representation_count[4];
    double time;
} ages_crowd_world_stats;
#define AGES_CROWD_WORLD_STATS_VERSION 1u
AGES_ASSERT_SIZE(ages_crowd_world_stats, 64);

/* For debug drawing one agent. */
typedef struct ages_crowd_agent_debug {
    uint32_t size; uint32_t version; /* AGES_CROWD_AGENT_DEBUG_VERSION */
    uint32_t next_lane;
    uint32_t exit_link_type;
    uint32_t path_point_count;
    uint32_t flags;
    ages_vec3 path_points[3];
    ages_vec3 steering_force;
    ages_vec3 avoidance_force;
    ages_vec3 desired_velocity;
} ages_crowd_agent_debug;
#define AGES_CROWD_AGENT_DEBUG_VERSION 1u
AGES_ASSERT_SIZE(ages_crowd_agent_debug, 96);

/* ---- function table ------------------------------------------------------ */

typedef struct ages_crowd_api {
    uint32_t size; uint32_t version; /* sizeof(ages_crowd_api), AGES_CROWD_API_MINOR */

    /* READ: UE's default values, converted to host units. */
    ages_result (AGES_CALL *default_agent_type)(ages_plugin_ctx* ctx, ages_crowd_agent_type* out_type);
    /* READ */
    ages_result (AGES_CALL *default_lod_params)(ages_plugin_ctx* ctx, ages_crowd_lod_params* out_params);

    /* MAIN: cooks `desc` into a graph blob written to `out`. Same input, same
     * bytes. AGES_ERR_INVALID_ARG names the first bad element in the log. */
    ages_result (AGES_CALL *graph_build)(ages_plugin_ctx* ctx, const ages_crowd_graph_desc* desc, const ages_writer* out);
    /* MAIN: copies the blob. AGES_ERR_STATE if the id is registered. Graphs are
     * not part of the state blob. */
    ages_result (AGES_CALL *graph_register)(ages_plugin_ctx* ctx, uint64_t graph_id, const void* blob, uint64_t blob_size);
    /* MAIN: AGES_ERR_STATE while a world uses it. */
    ages_result (AGES_CALL *graph_unregister)(ages_plugin_ctx* ctx, uint64_t graph_id);
    /* READ */
    ages_result (AGES_CALL *graph_info)(ages_plugin_ctx* ctx, uint64_t graph_id, ages_crowd_graph_info* out_info);

    /* READ: for each position, the nearest point on a lane within radius whose
     * tags pass `filter` (may be null). Ties go to the lower lane index. */
    ages_result (AGES_CALL *find_nearest_lanes)(ages_plugin_ctx* ctx, uint64_t graph_id,
                                                const ages_vec3* positions, uint32_t count, float radius,
                                                const ages_crowd_tag_filter* filter,
                                                ages_crowd_lane_location* out_locations);
    /* READ */
    ages_result (AGES_CALL *lane_locations)(ages_plugin_ctx* ctx, uint64_t graph_id,
                                            const ages_crowd_lane_ref* refs, uint32_t count,
                                            ages_crowd_lane_location* out_locations);
    /* READ */
    ages_result (AGES_CALL *lane_info)(ages_plugin_ctx* ctx, uint64_t graph_id, uint32_t lane,
                                       ages_crowd_lane_info* out_info);
    /* READ: AGES_ERR_BUFFER_TOO_SMALL with *out_count = needed. */
    ages_result (AGES_CALL *lane_links)(ages_plugin_ctx* ctx, uint64_t graph_id, uint32_t lane,
                                        ages_crowd_link* out_links, uint32_t capacity, uint32_t* out_count);
    /* READ: the lane's centre polyline; same buffer rule. */
    ages_result (AGES_CALL *lane_points)(ages_plugin_ctx* ctx, uint64_t graph_id, uint32_t lane,
                                         ages_vec3* out_points, uint32_t capacity, uint32_t* out_count);
    /* READ: lanes from start to goal, both included, over outgoing and adjacent
     * links. AGES_CROWD_ERR_NO_PATH. Milestone 2. */
    ages_result (AGES_CALL *find_path)(ages_plugin_ctx* ctx, uint64_t graph_id,
                                       const ages_crowd_lane_ref* start, const ages_crowd_lane_ref* goal,
                                       const ages_crowd_tag_filter* filter,
                                       uint32_t* out_lanes, uint32_t capacity, uint32_t* out_count);

    /* MAIN: agent types belong to the context, not to a world, and are not part
     * of the state blob (the host re-registers them before state_load).
     * Registering an existing id replaces it. */
    ages_result (AGES_CALL *agent_type_register)(ages_plugin_ctx* ctx, uint64_t type_id, const ages_crowd_agent_type* type);
    /* MAIN: AGES_ERR_STATE while an agent uses it. */
    ages_result (AGES_CALL *agent_type_unregister)(ages_plugin_ctx* ctx, uint64_t type_id);

    /* MAIN */
    ages_result (AGES_CALL *world_create)(ages_plugin_ctx* ctx, const ages_crowd_world_desc* desc, ages_crowd_world* out_world);
    /* MAIN */
    ages_result (AGES_CALL *world_destroy)(ages_plugin_ctx* ctx, ages_crowd_world world);
    /* MAIN */
    ages_result (AGES_CALL *world_set_lod_params)(ages_plugin_ctx* ctx, ages_crowd_world world,
                                                  const ages_crowd_lod_params* params);

    /* MAIN: all or nothing; AGES_ERR_STATE when capacity is exceeded. A desc
     * whose lane cannot be found creates an OFF_LANE agent that stands. */
    ages_result (AGES_CALL *agents_create)(ages_plugin_ctx* ctx, ages_crowd_world world,
                                           const ages_crowd_agent_desc* descs, uint32_t count,
                                           ages_crowd_agent* out_agents);
    /* MAIN: stale handles are skipped; returns the first error. Same rule for
     * set_goal and teleport. */
    ages_result (AGES_CALL *agents_destroy)(ages_plugin_ctx* ctx, ages_crowd_world world,
                                            const ages_crowd_agent* agents, uint32_t count);
    /* MAIN */
    ages_result (AGES_CALL *agents_set_goal)(ages_plugin_ctx* ctx, ages_crowd_world world,
                                             const ages_crowd_agent* agents, const ages_crowd_goal* goals,
                                             uint32_t count);
    /* MAIN: moves the agent and reattaches it to the nearest lane. */
    ages_result (AGES_CALL *agents_teleport)(ages_plugin_ctx* ctx, ages_crowd_world world,
                                             const ages_crowd_agent* agents, const ages_vec3* positions,
                                             uint32_t count);
    /* READ */
    ages_result (AGES_CALL *agents_get)(ages_plugin_ctx* ctx, ages_crowd_world world,
                                        const ages_crowd_agent* agents, uint32_t count,
                                        ages_crowd_agent_state* out_states);

    /* MAIN: replaces the whole obstacle set. */
    ages_result (AGES_CALL *obstacles_set)(ages_plugin_ctx* ctx, ages_crowd_world world,
                                           const ages_crowd_obstacle* obstacles, uint32_t count);
    /* MAIN: a closed lane may not be entered; agents wait or choose another. */
    ages_result (AGES_CALL *lanes_set_open)(ages_plugin_ctx* ctx, ages_crowd_world world,
                                            const uint32_t* lanes, uint32_t count, uint32_t open);
    /* MAIN: milestone 3 (AGES_ERR_UNSUPPORTED before). */
    ages_result (AGES_CALL *disturbance_add)(ages_plugin_ctx* ctx, ages_crowd_world world,
                                             const ages_crowd_disturbance* disturbance);

    /* MAIN: the whole frame. dt >= 0; viewers may be null when count is 0 (then
     * every agent is LOD HIGH). */
    ages_result (AGES_CALL *step)(ages_plugin_ctx* ctx, ages_crowd_world world, float dt,
                                  const ages_crowd_viewer* viewers, uint32_t viewer_count);
    /* MAIN: *out_slot_count is the bound of the RANGE phases. */
    ages_result (AGES_CALL *step_begin)(ages_plugin_ctx* ctx, ages_crowd_world world, float dt,
                                        const ages_crowd_viewer* viewers, uint32_t viewer_count,
                                        uint32_t* out_slot_count);
    /* RANGE */
    ages_result (AGES_CALL *lod_range)(ages_plugin_ctx* ctx, ages_crowd_world world, uint32_t begin, uint32_t end);
    /* MAIN: count caps, representation, tick selection. */
    ages_result (AGES_CALL *lod_commit)(ages_plugin_ctx* ctx, ages_crowd_world world);
    /* RANGE */
    ages_result (AGES_CALL *follow_range)(ages_plugin_ctx* ctx, ages_crowd_world world, uint32_t begin, uint32_t end);
    /* RANGE */
    ages_result (AGES_CALL *steer_range)(ages_plugin_ctx* ctx, ages_crowd_world world, uint32_t begin, uint32_t end);
    /* RANGE */
    ages_result (AGES_CALL *move_range)(ages_plugin_ctx* ctx, ages_crowd_world world, uint32_t begin, uint32_t end);
    /* MAIN: lane occupancy, waiting slots, events, in slot order. */
    ages_result (AGES_CALL *step_end)(ages_plugin_ctx* ctx, ages_crowd_world world);

    /* RANGE: for slot i in [begin, end), writes an ages_transform (scale 1) at
     * element i of `transforms` and an ages_crowd_slot_info at element i of
     * `infos` (may be null). Both views need count >= end. The view structs are
     * only read during the call. Allowed outside a frame, or after move_range. */
    ages_result (AGES_CALL *write_poses_range)(ages_plugin_ctx* ctx, ages_crowd_world world,
                                               uint32_t begin, uint32_t end,
                                               const ages_view* transforms, const ages_view* infos);
    /* MAIN: removes and returns up to capacity events, oldest first. */
    ages_result (AGES_CALL *events_drain)(ages_plugin_ctx* ctx, ages_crowd_world world,
                                          ages_crowd_event* out_events, uint32_t capacity, uint32_t* out_count);
    /* READ */
    ages_result (AGES_CALL *world_stats)(ages_plugin_ctx* ctx, ages_crowd_world world, ages_crowd_world_stats* out_stats);
    /* READ: agents per lane index; capacity >= lane_count. */
    ages_result (AGES_CALL *lane_occupancy)(ages_plugin_ctx* ctx, ages_crowd_world world,
                                            uint32_t* out_counts, uint32_t capacity);
    /* READ */
    ages_result (AGES_CALL *agent_debug)(ages_plugin_ctx* ctx, ages_crowd_world world, ages_crowd_agent agent,
                                         ages_crowd_agent_debug* out_debug);
} ages_crowd_api;
AGES_ASSERT_SIZE(ages_crowd_api, 8 + 38 * 8);

AGES_END_C

#endif /* AGES_CROWD_H */
