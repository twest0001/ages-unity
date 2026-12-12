// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Internal C++ contract of the "crowd" library (never crosses the ABI). It is
// the whole interface between track A (plugin, graph, state) and track B
// (agent simulation): each side implements the functions marked with its letter,
// in src/ (our own code) or epic/ (ported code), and includes only this header.
//
// Lead-owned: a track that needs a change sends the lead the diff and reason.
#ifndef AGES_CROWD_INTERNAL_H
#define AGES_CROWD_INTERNAL_H

#include <stdint.h>

#include "ages/ages_crowd.h"
#include "ages/core/core.hpp"

namespace ages {
namespace crowd {

// fmin and fmax without libm (the plugin links no maths library): a NaN argument yields the other one.
inline float min_f(float a, float b) { return a != a || b < a ? b : a; }
inline float max_f(float a, float b) { return a != a || b > a ? b : a; }

// ---- space ------------------------------------------------------------------

struct Frame {
    ages_vec3 up, forward, right;  // unit, from ages_space
    float units_per_meter;         // 1 / meters_per_unit
    int32_t handedness;            // AGES_HANDED_*
};

// The vector to the right of someone facing `dir` with frame.up up.
inline ages_vec3 right_of(const Frame& f, const ages_vec3& dir)
{
    const ages_vec3 c = { f.up.y * dir.z - f.up.z * dir.y,
                          f.up.z * dir.x - f.up.x * dir.z,
                          f.up.x * dir.y - f.up.y * dir.x };  // cross(up, dir)
    if (f.handedness == AGES_HANDED_LEFT) return c;
    const ages_vec3 n = { -c.x, -c.y, -c.z };
    return n;
}

// ---- lane graph (A) -----------------------------------------------------------

struct GraphZone {
    uint32_t lanes_begin, lanes_end;
    uint32_t tags;
    ages_vec3 bounds_min, bounds_max;
};

struct GraphLane {
    float width;
    uint32_t tags;
    uint32_t points_begin, points_end;  // at least 2 points
    uint32_t links_begin, links_end;
    uint32_t zone;
    uint32_t start_entry, end_entry;
};

struct GraphPoint {
    ages_vec3 position;
    float distance;     // along its lane, ascending from 0
    ages_vec3 tangent;  // unit, direction of travel (miter direction at joints)
    ages_vec3 up;       // unit
};

struct Graph {
    uint64_t id = 0;
    uint32_t users = 0;  // worlds
    Array<GraphZone> zones;
    Array<GraphLane> lanes;
    Array<GraphPoint> points;
    Array<ages_crowd_link> links;  // grouped by source lane
    ages_vec3 bounds_min = { 0, 0, 0 }, bounds_max = { 0, 0, 0 };
    // Zone lookup grid, private to A.
    Array<uint32_t> grid_start, grid_items;
    uint32_t grid_dim[3] = { 0, 0, 0 };
    float grid_cell = 0.0f;
};

// All of these require a valid lane index. Distances are clamped to the lane.
float lane_length(const Graph& g, uint32_t lane);                                  // A
uint32_t lane_segment(const Graph& g, uint32_t lane, float distance);              // A: point index starting the segment
void lane_sample(const Graph& g, uint32_t lane, float distance,                    // A: any out pointer may be null
                 ages_vec3* position, ages_vec3* tangent, ages_vec3* up);
void lane_nearest(const Graph& g, uint32_t lane, const ages_vec3& p,               // A
                  float* out_distance, float* out_distance_sq);
// A: ties go to the lower lane index. False when nothing is within radius.
bool graph_nearest(const Graph& g, const ages_vec3& p, float radius,
                   const ages_crowd_tag_filter* filter, ages_crowd_lane_location* out);
// A (milestone 2): AGES_CROWD_ERR_NO_PATH when unreachable. `closed` has one byte
// per lane (non-zero = may not be entered) or is null. `out` is replaced.
ages_result graph_find_path(const Graph& g, const Host& host, const ages_crowd_lane_ref& start,
                            const ages_crowd_lane_ref& goal, const ages_crowd_tag_filter* filter,
                            const uint8_t* closed, Array<uint32_t>& out);

inline bool tags_pass(const ages_crowd_tag_filter& f, uint32_t mask)
{
    return (f.any == 0 || (mask & f.any) != 0) && (mask & f.all) == f.all && (mask & f.none) == 0;
}

// ---- agents -------------------------------------------------------------------
// Rows are plain data with no pointers: A writes them raw into the state blob.
// Keep explicit padding. Rows are zero-filled when created.

struct CachedLane {  // a window of the current lane around the agent
    uint32_t lane;
    float lane_length;
    float lane_width;
    float left_space, right_space;  // free width beside the lane
    uint32_t point_count;           // <= 5
    uint32_t cache_id;
    ages_vec3 points[5];
    ages_vec3 tangents[5];
    float distances[5];
};

#define AGES_CROWD_PATHPOINT_OFF_LANE     1u
#define AGES_CROWD_PATHPOINT_LANE_EXTREMA 2u

struct PathPoint {
    ages_vec3 position;
    ages_vec3 tangent;
    float lane_distance;
    float path_distance;
    uint32_t flags;  // AGES_CROWD_PATHPOINT_*
};

#define AGES_CROWD_PATH_REVERSE 1u
#define AGES_CROWD_PATH_PARTIAL 2u
#define AGES_CROWD_PATH_DONE    4u

struct ShortPath {  // the next few metres to walk
    PathPoint points[3];
    uint32_t point_count;
    uint32_t next_lane;   // AGES_CROWD_NO_LANE = stop at the end
    uint32_t next_link;   // AGES_CROWD_LINK_* type used to reach next_lane
    uint32_t flags;       // AGES_CROWD_PATH_*
    uint32_t end_action;  // AGES_CROWD_ACTION_*
    float progress;
};

#define AGES_CROWD_ACTION_STAND 0u
#define AGES_CROWD_ACTION_MOVE  1u

struct MoveTarget {  // written by follow, read by steer and move
    ages_vec3 center;
    ages_vec3 forward;
    float distance_to_goal;
    float desired_speed;
    float action_time;  // world time the action began
    uint32_t action;    // AGES_CROWD_ACTION_*
    uint32_t intent_at_goal;
    uint32_t action_id;
};

#define AGES_CROWD_PENDING_LANE_CHANGED 1u
#define AGES_CROWD_PENDING_ARRIVED      2u
#define AGES_CROWD_PENDING_WANTS_WAIT   4u
#define AGES_CROWD_PENDING_GOAL_FAILED  8u

struct AgentRow {
    // identity (A sets user/type_id at create; B owns the rest)
    uint64_t user;
    uint64_t type_id;
    uint32_t type_index;  // into the context's type table; A refreshes it after load and in step_begin
    uint32_t flags;       // AGES_CROWD_AGENT_*
    ages::Rng rng;
    // pose (move)
    ages_vec3 position;
    ages_vec3 velocity;
    ages_quat rotation;
    // lane and path (follow)
    uint32_t lane;
    float distance;
    uint32_t prev_lane;  // lane before PENDING_LANE_CHANGED, for occupancy
    uint32_t pending;    // AGES_CROWD_PENDING_*, consumed by step_end
    CachedLane cache;
    ShortPath path;
    MoveTarget target;
    ages_crowd_goal goal;
    int32_t wait_slot;  // -1 = none
    float speed;        // chosen walk speed including variance
    // steering (steer)
    ages_vec3 desired_velocity;
    ages_vec3 steering_force;
    ages_vec3 avoidance_force;
    ages_vec3 ghost_position;  // standing agents
    ages_vec3 ghost_velocity;
    float tracked_target_speed;
    float target_cooldown;
    uint32_t steer_flags;  // private to B
    // level of detail (lod)
    uint32_t lod, prev_lod;
    uint32_t visibility;
    uint32_t representation, prev_representation;
    float significance;
    float viewer_distance_sq;
    float tick_accumulator;
    float tick_dt;  // > 0 when the agent updates this frame
};
static_assert(sizeof(AgentRow) == 576, "AgentRow must have no padding: it is written raw into the state blob");

struct AgentType {
    uint64_t id;
    uint32_t users;  // live agents
    uint32_t live;   // 0 = free entry; entries never move, so type_index stays valid
    ages_crowd_agent_type desc;
};

// ---- world --------------------------------------------------------------------

#define AGES_CROWD_PHASE_IDLE      0u
#define AGES_CROWD_PHASE_BEGUN     1u  // step_begin done: lod_range, lod_commit
#define AGES_CROWD_PHASE_COMMITTED 2u  // lod_commit done: follow, steer, move, step_end

struct SimWorld;  // private to B: neighbour snapshot and grid, occupancy, wait areas, escape data

struct World {
    Host host;
    Graph* graph = nullptr;
    Frame frame = {};
    uint64_t seed = 0;
    HandlePool agents;       // unordered pool; slot = HandlePool::index(id)
    Array<AgentRow> rows;    // size = capacity, fixed at create
    const Array<AgentType>* types = nullptr;
    Array<ages_crowd_obstacle> obstacles;
    Array<ages_crowd_viewer> viewers;
    Array<ages_crowd_event> events;  // oldest first
    Array<uint8_t> lane_closed;      // one per lane
    ages_crowd_lod_params lod = {};
    SimWorld* sim = nullptr;
    double time = 0.0;
    float dt = 0.0f;
    uint32_t phase = AGES_CROWD_PHASE_IDLE;
    uint32_t slot_count = 0;  // set by step_begin
    uint32_t event_capacity = 0;
    uint32_t events_dropped = 0;
    uint32_t obstacle_capacity = 0;
    float cell_size = 0.0f;  // neighbour grid cell; 0 = B's default
};

// MAIN. A full queue drops the new event and counts it.
inline void world_push_event(World& w, uint32_t kind, uint32_t lane, uint32_t slot)
{
    const ages_crowd_event e = { kind, lane, { w.agents.id_of_index(slot) }, w.rows[slot].user };
    if (w.events.size() >= w.event_capacity || !w.events.push(e)) ++w.events_dropped;
}

// ---- simulation (B) -------------------------------------------------------------
// Callers (A) have already validated handles, pointers, counts and the phase.
// RANGE functions write only rows [begin, end) and read the graph, types,
// settings and B's snapshot; they never allocate.

void sim_default_agent_type(const ages_space& space, ages_crowd_agent_type* out);
void sim_default_lod_params(const ages_space& space, ages_crowd_lod_params* out);
bool sim_agent_type_valid(const ages_crowd_agent_type& type);  // finite, in range
bool sim_lod_params_valid(const ages_crowd_lod_params& params);

bool sim_world_create(World& w);  // sets w.sim; false when out of memory
void sim_world_destroy(World& w);

// The row is zeroed except user, type_id, type_index and flags (= ALIVE, which
// B keeps set), and the slot is live. A has already resolved desc.lane and
// desc.distance; AGES_CROWD_NO_LANE means no lane was found: B marks the agent
// OFF_LANE and keeps it standing.
void sim_agent_init(World& w, uint32_t slot, const ages_crowd_agent_desc& desc);
void sim_agent_remove(World& w, uint32_t slot);  // releases occupancy and wait slot
void sim_agent_set_goal(World& w, uint32_t slot, const ages_crowd_goal& goal);
void sim_agent_teleport(World& w, uint32_t slot, const ages_vec3& position);

ages_result sim_step_begin(World& w);  // w.dt, w.time, w.viewers, w.slot_count are set
void sim_lod_range(World& w, uint32_t begin, uint32_t end);
void sim_lod_commit(World& w);
void sim_follow_range(World& w, uint32_t begin, uint32_t end);
void sim_steer_range(World& w, uint32_t begin, uint32_t end);
void sim_move_range(World& w, uint32_t begin, uint32_t end);
void sim_step_end(World& w);

ages_result sim_lanes_set_open(World& w, const uint32_t* lanes, uint32_t count, uint32_t open);
ages_result sim_disturbance_add(World& w, const ages_crowd_disturbance& d);  // AGES_ERR_UNSUPPORTED until M3
void sim_lane_occupancy(const World& w, uint32_t* out_counts);  // lanes.size() entries
void sim_agent_debug(const World& w, uint32_t slot, ages_crowd_agent_debug* out);  // debug fields from the row

// State: B writes and reads the payload of its own two chunks; A opens and closes
// them. Loading validates everything (blobs are untrusted).
bool sim_save_lanes(const World& w, BlobWriter& out);
ages_result sim_load_lanes(World& w, BlobReader& in);
bool sim_save_disturbances(const World& w, BlobWriter& out);
ages_result sim_load_disturbances(World& w, BlobReader& in);
// True when a row loaded from a blob is safe to simulate (indices, counts, NaN).
bool sim_row_valid(const World& w, const AgentRow& row);

}  // namespace crowd
}  // namespace ages

#endif
